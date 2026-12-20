#include <cstdio>
#include "HttpResponse.hpp"
#include "CgiHandler.hpp"
#include "Multipart.hpp"
#include "FileQueue.hpp"
#include <fstream>
#include <sstream>
#include <iostream>
#include <algorithm>
#include <cstdlib>
#include <cctype>
#include <sys/stat.h>
#include <sys/types.h>
#include <dirent.h>
#include <unistd.h>
#include <fcntl.h>
#include <ctime>

static const time_t SESSION_LIFETIME = 3600;

HttpResponse::HttpResponse() :
	statusCode("200"),
	statusMessage("OK"),
	contentType("text/html; charset=utf-8"),
	isFileResponse(false),
	fileSize(0),
	action(BODY_NONE),
	maxBodySize(0),
	location(NULL),
	uploadSink(NULL),
	parser(NULL)
	{}

std::string HttpResponse::reasonPhrase(int code) {
	switch (code) {
		case 100: return ("Continue");
		case 200: return ("OK");
		case 201: return ("Created");
		case 204: return ("No Content");
		case 301: return ("Moved Permanently");
		case 302: return ("Found");
		case 303: return ("See Other");
		case 307: return ("Temporary Redirect");
		case 308: return ("Permanent Redirect");
		case 400: return ("Bad Request");
		case 403: return ("Forbidden");
		case 404: return ("Not Found");
		case 405: return ("Method Not Allowed");
		case 408: return ("Request Timeout");
		case 411: return ("Length Required");
		case 413: return ("Payload Too Large");
		case 414: return ("URI Too Long");
		case 431: return ("Request Header Fields Too Large");
		case 500: return ("Internal Server Error");
		case 501: return ("Not Implemented");
		case 502: return ("Bad Gateway");
		case 504: return ("Gateway Timeout");
		case 505: return ("HTTP Version Not Supported");
		default: return ("Unknown");
	}
}

void HttpResponse::setStatus(int code) {
	std::ostringstream ss;
	ss << code;
	statusCode = ss.str();
	statusMessage = reasonPhrase(code);
}

void HttpResponse::setStatus(int code, const std::string &reason) {
	setStatus(code);
	if (!reason.empty())
		statusMessage = reason;
}

void HttpResponse::setContentType(const std::string &type) {
	contentType = type;
}

void HttpResponse::addHeader(const std::string &name, const std::string &value) {
	extraHeaders.push_back(std::make_pair(name, value));
}

void HttpResponse::setFileBody(const std::string &path, size_t size) {
	isFileResponse = true;
	filePath = path;
	fileSize = size;
}

static std::string toLower(const std::string &str) {
	std::string result = str;
	for (size_t i = 0; i < result.length(); ++i)
		result[i] = std::tolower(static_cast<unsigned char>(result[i]));
	return (result);
}

// Content-Type from the extension of the last path component.
static std::string mimeType(const std::string &path) {
	size_t slash = path.rfind('/');
	size_t dot = path.rfind('.');
	if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
		return ("application/octet-stream");
	std::string ext = toLower(path.substr(dot + 1));
	if (ext == "html" || ext == "htm") return ("text/html; charset=utf-8");
	if (ext == "css") return ("text/css");
	if (ext == "js") return ("application/javascript");
	if (ext == "json") return ("application/json");
	if (ext == "txt") return ("text/plain; charset=utf-8");
	if (ext == "png") return ("image/png");
	if (ext == "jpg" || ext == "jpeg") return ("image/jpeg");
	if (ext == "gif") return ("image/gif");
	if (ext == "svg") return ("image/svg+xml");
	if (ext == "ico") return ("image/x-icon");
	if (ext == "webp") return ("image/webp");
	if (ext == "pdf") return ("application/pdf");
	if (ext == "mp4") return ("video/mp4");
	if (ext == "mp3") return ("audio/mpeg");
	return ("application/octet-stream");
}

static std::string htmlEscape(const std::string &text) {
	std::string result;
	for (size_t i = 0; i < text.length(); ++i) {
		switch (text[i]) {
			case '&': result += "&amp;"; break;
			case '<': result += "&lt;"; break;
			case '>': result += "&gt;"; break;
			case '"': result += "&quot;"; break;
			case '\'': result += "&#39;"; break;
			default: result += text[i];
		}
	}
	return (result);
}

// Percent-encodes everything outside [A-Za-z0-9._~/-] so the path is safe inside an href.
static std::string urlEncodePath(const std::string &path) {
	static const char hex[] = "0123456789ABCDEF";
	std::string result;
	for (size_t i = 0; i < path.length(); ++i) {
		unsigned char c = path[i];
		if (std::isalnum(c) || c == '.' || c == '_' || c == '~' || c == '/' || c == '-')
			result += c;
		else {
			result += '%';
			result += hex[c >> 4];
			result += hex[c & 15];
		}
	}
	return (result);
}

static int hexDigit(char c) {
	if (c >= '0' && c <= '9') return (c - '0');
	if (c >= 'a' && c <= 'f') return (c - 'a' + 10);
	if (c >= 'A' && c <= 'F') return (c - 'A' + 10);
	return (-1);
}

// application/x-www-form-urlencoded value: '+' is a space and %XX a byte.
static std::string formDecode(const std::string &value) {
	std::string result;
	for (size_t i = 0; i < value.length(); ++i) {
		if (value[i] == '+')
			result += ' ';
		else if (value[i] == '%' && i + 2 < value.length()
			&& hexDigit(value[i + 1]) >= 0 && hexDigit(value[i + 2]) >= 0) {
			result += static_cast<char>(hexDigit(value[i + 1]) * 16 + hexDigit(value[i + 2]));
			i += 2;
		}
		else
			result += value[i];
	}
	return (result);
}

void HttpResponse::setErrorResponse(int code, const ServerConfig *srv) {
	setStatus(code);
	isFileResponse = false;
	contentType = "text/html; charset=utf-8";
	const std::string *page = srv ? srv->getErrorPageContent(code) : NULL;
	if (page)
		body = *page;
	else
		body = "<html><body><h1>" + statusCode + " " + statusMessage + "</h1></body></html>";
}

std::string HttpResponse::buildResponseHeader() const {
	std::ostringstream response;
	size_t bodyLen = isFileResponse ? fileSize : body.length();
	response << "HTTP/1.1 " << statusCode << " " << statusMessage << "\r\n";
	response << "Content-Type: " << contentType << "\r\n";
	response << "Content-Length: " << bodyLen << "\r\n";
	if (!redirectUrl.empty())
		response << "Location: " << redirectUrl << "\r\n";
	for (size_t i = 0; i < extraHeaders.size(); ++i)
		response << extraHeaders[i].first << ": " << extraHeaders[i].second << "\r\n";
	for (size_t i = 0; i < cookies.size(); ++i)
		response << "Set-Cookie: " << cookies[i] << "\r\n";
	response << "Connection: close\r\n";
	response << "\r\n";
	return (response.str());
}

std::string HttpResponse::buildResponseString() const {
	if (isFileResponse)
		return (buildResponseHeader());
	std::string header = buildResponseHeader();
	return (header + body);
}

bool HttpResponse::getIsFileResponse() const {
	return (isFileResponse);
}

const std::string &HttpResponse::getFilePath() const {
	return (filePath);
}

size_t HttpResponse::getFileSize() const {
	return (fileSize);
}

const std::string &HttpResponse::getCgiScriptPath() const {
	return (cgiScriptPath);
}

const std::string &HttpResponse::getCgiExecPath() const {
	return (cgiExecPath);
}

const std::string &HttpResponse::getCgiScriptName() const {
	return (cgiScriptName);
}

const std::string &HttpResponse::getCgiPathInfo() const {
	return (cgiPathInfo);
}

static std::string newSessionId() {
	static unsigned long counter = 0;
	std::ostringstream sid;
	sid << "sess_" << std::hex << static_cast<unsigned long>(SocketUtils::getCurrentTime())
		<< std::rand() << ++counter << std::rand();
	return (sid.str());
}

// Bonus routes /session_login and /session_profile; returns false for any other path.
// The login POST only reads its (small) body later, in finishSessionLogin.
bool HttpResponse::handleSession(const HttpRequest &req, SessionMap &sessions) {
	if (req.getPath() == "/session_login" && req.getMethod() == "GET") {
		body = "<html><body><h1 style='color:blue;'>Login (Bonus Sessions)</h1><form method='POST' action='/session_login'><input type='text' name='username' placeholder='Seu Nome'><input type='submit' value='Logar'></form></body></html>";
		action = BODY_NONE;
		return (true);
	}
	if (req.getPath() == "/session_login" && req.getMethod() == "POST") {
		action = BODY_MEMORY;
		maxBodySize = MEMORY_BODY_LIMIT;
		return (true);
	}
	if (req.getPath() == "/session_profile") {
		std::string sessionId = req.getCookie("session_id");
		std::string username = getSessionData(sessions, sessionId, "user");
		if (username.empty()) {
			body = "<html><body style='font-family: sans-serif;'><h1 style='color:red;'>Nao logado!</h1><p>Nenhuma sessao ativa foi detectada nos cookies.</p><a href='/session_login'>Ir para a pagina de Login</a></body></html>";
		}
		else {
			body = "<html><body style='font-family: sans-serif;'><h1 style='color:green;'>Bem-vindo ao seu Perfil, " + htmlEscape(username) + "!</h1><p>Sua ID de sessao armazena no map do webserv: <strong>" + htmlEscape(sessionId) + "</strong></p><a href='/session_login'>Logar novamente</a></body></html>";
		}
		action = BODY_NONE;
		return (true);
	}
	return (false);
}

// Sessions older than SESSION_LIFETIME are dropped at every login.
void HttpResponse::finishSessionLogin(SessionMap &sessions, const std::string &reqBody) {
	time_t now = SocketUtils::getCurrentTime();
	SessionMap::iterator it = sessions.begin();
	while (it != sessions.end()) {
		if (now - std::atol(it->second["created"].c_str()) > SESSION_LIFETIME)
			sessions.erase(it++);
		else
			++it;
	}
	std::string username = "Anonymous";
	std::string field = "&" + reqBody;
	size_t pos = field.find("&username=");
	if (pos != std::string::npos) {
		pos += 10;
		size_t ampersand = field.find('&', pos);
		if (ampersand == std::string::npos)
			ampersand = field.length();
		std::string decoded = formDecode(field.substr(pos, ampersand - pos));
		if (!decoded.empty())
			username = decoded;
	}
	std::string sessionId = newSessionId();
	std::ostringstream created;
	created << now;
	setSessionData(sessions, sessionId, "user", username);
	setSessionData(sessions, sessionId, "created", created.str());
	addCookie("session_id=" + sessionId + "; Path=/; HttpOnly");
	setStatus(302);
	redirectUrl = "/session_profile";
}

static std::string stripTrailingSlash(const std::string &path) {
	if (path.length() > 1 && path[path.length() - 1] == '/')
		return (path.substr(0, path.length() - 1));
	return (path);
}

// Maps a URL path inside the location to a file under root.
static std::string mapToFile(const std::string &root, const std::string &locPath, const std::string &urlPath) {
	std::string sub = urlPath.length() > locPath.length() ? urlPath.substr(locPath.length()) : "";
	std::string result = root;
	if (!sub.empty() && sub[0] != '/' && (result.empty() || result[result.length() - 1] != '/'))
		result += "/";
	return (result + sub);
}

// Finds the first path segment (after the location prefix) ending with a CGI extension.
// scriptUrl is the path up to that segment and extra the rest (the CGI PATH_INFO).
static std::string findCgiScript(const LocationConfig &loc, const std::string &path, size_t prefixLen,
	std::string &scriptUrl, std::string &extra) {
	size_t start = prefixLen;
	while (start < path.length()) {
		if (path[start] == '/') {
			++start;
			continue;
		}
		size_t end = path.find('/', start);
		if (end == std::string::npos)
			end = path.length();
		std::string interpreter = loc.findCgiInterpreter(path.substr(start, end - start));
		if (!interpreter.empty()) {
			scriptUrl = path.substr(0, end);
			extra = path.substr(end);
			return (interpreter);
		}
		start = end;
	}
	return ("");
}

// Decides the response as soon as the headers are known. BODY_NONE means the response is
// ready; any other action tells the caller where the body goes before finish() is called
// (BODY_CGI: the caller runs the CGI instead).
HttpResponse::BodyAction HttpResponse::begin(const HttpRequest &req, const ServerConfig &serverConfig, SessionMap &sessions, size_t contentLength, FileQueue &queue) {
	maxBodySize = serverConfig.getClientMaxBodySize();
	if (handleSession(req, sessions)) {
		if (contentLength > maxBodySize) {
			setErrorResponse(413, &serverConfig);
			action = BODY_NONE;
		}
		return (action);
	}
	action = BODY_NONE;
	location = serverConfig.findLocation(req.getPath());
	if (!location) {
		setErrorResponse(404, &serverConfig);
		return (action);
	}
	if (location->getRedirectCode() != 0) {
		setStatus(location->getRedirectCode());
		redirectUrl = location->getRedirectUrl();
		body = "<html><body><h1>" + statusCode + " " + statusMessage + "</h1></body></html>";
		return (action);
	}
	if (!location->allowsMethod(req.getMethod())) {
		setErrorResponse(405, &serverConfig);
		const std::vector<std::string> &allowed = location->getAllowedMethods();
		std::string allowHeader;
		for (size_t i = 0; i < allowed.size(); ++i)
			allowHeader += (i ? ", " : "") + allowed[i];
		addHeader("Allow", allowHeader);
		return (action);
	}
	if (location->getClientMaxBodySize() > 0)
		maxBodySize = location->getClientMaxBodySize();
	if (contentLength > maxBodySize) {
		setErrorResponse(413, &serverConfig);
		return (action);
	}
	std::string rootPath = location->getRoot().empty() ? serverConfig.getRoot() : location->getRoot();
	std::string locPath = stripTrailingSlash(location->getPath());
	std::string scriptUrl;
	std::string extraPath;
	std::string interpreter = findCgiScript(*location, req.getPath(), locPath == "/" ? 0 : locPath.length(), scriptUrl, extraPath);
	if (!interpreter.empty() && location->runsCgiFor(req.getMethod())) {
		cgiScriptPath = mapToFile(rootPath, locPath, scriptUrl);
		cgiExecPath = interpreter;
		cgiScriptName = scriptUrl;
		cgiPathInfo = extraPath.empty() ? req.getPath() : extraPath;
		action = BODY_CGI;
		return (action);
	}
	std::string targetFile = mapToFile(rootPath, locPath, stripTrailingSlash(req.getPath()));
	if (req.getMethod() == "GET")
		handleGet(req, serverConfig, targetFile, location);
	else if (req.getMethod() == "DELETE")
		handleDelete(serverConfig, targetFile);
	else if (location->getUploadStore().empty())
		action = BODY_DISCARD;
	else if (beginUpload(req, serverConfig, queue))
		action = BODY_UPLOAD;
	return (action);
}

size_t HttpResponse::getMaxBodySize() const {
	return (maxBodySize);
}

// Called once the whole body was received and written.
void HttpResponse::finish(const HttpRequest &, const ServerConfig &serverConfig, SessionMap &sessions, const std::string &bodyHead, size_t bodySize) {
	if (action == BODY_MEMORY)
		finishSessionLogin(sessions, bodyHead);
	else if (action == BODY_UPLOAD)
		finishUpload(serverConfig);
	else if (action == BODY_DISCARD) {
		std::ostringstream ss;
		ss << "<html><body><h1>Body received: " << bodySize << " bytes</h1></body></html>";
		setStatus(200);
		body = ss.str();
	}
	action = BODY_NONE;
}

void HttpResponse::serveFile(const ServerConfig &serverConfig, const std::string &path, const struct stat &fileStat) {
	if (!S_ISREG(fileStat.st_mode) || access(path.c_str(), R_OK) != 0) {
		setErrorResponse(403, &serverConfig);
		return;
	}
	setStatus(200);
	contentType = mimeType(path);
	setFileBody(path, fileStat.st_size);
}

void HttpResponse::handleGet(const HttpRequest &req, const ServerConfig &serverConfig, const std::string &targetFile, const LocationConfig *matchedLoc) {
	struct stat fileStat;
	if (stat(targetFile.c_str(), &fileStat) != 0) {
		setErrorResponse(404, &serverConfig);
		return;
	}
	if (!S_ISDIR(fileStat.st_mode)) {
		serveFile(serverConfig, targetFile, fileStat);
		return;
	}
	std::string index = matchedLoc->getIndex().empty() ? serverConfig.getIndex() : matchedLoc->getIndex();
	if (!index.empty()) {
		std::string indexFile = targetFile + "/" + index;
		struct stat indexStat;
		if (stat(indexFile.c_str(), &indexStat) == 0 && !S_ISDIR(indexStat.st_mode)) {
			serveFile(serverConfig, indexFile, indexStat);
			return;
		}
	}
	if (matchedLoc->getAutoindex())
		listDirectory(req, serverConfig, targetFile, matchedLoc);
	else
		setErrorResponse(404, &serverConfig);
}

// Directory listing with absolute links built from the request path.
void HttpResponse::listDirectory(const HttpRequest &req, const ServerConfig &serverConfig, const std::string &dirPath, const LocationConfig *matchedLoc) {
	DIR *dir = opendir(dirPath.c_str());
	if (!dir) {
		setErrorResponse(403, &serverConfig);
		return;
	}
	std::vector<std::string> names;
	struct dirent *entry;
	while ((entry = readdir(dir)) != NULL) {
		std::string name = entry->d_name;
		if (name != "." && name != "..")
			names.push_back(name);
	}
	closedir(dir);
	std::sort(names.begin(), names.end());
	std::string urlDir = req.getPath();
	if (urlDir[urlDir.length() - 1] != '/')
		urlDir += "/";
	std::string locUrl = matchedLoc->getPath();
	if (locUrl[locUrl.length() - 1] != '/')
		locUrl += "/";
	std::ostringstream page;
	page << "<html><head><title>Index of " << htmlEscape(urlDir) << "</title></head>";
	page << "<body><h1>Index of " << htmlEscape(urlDir) << "</h1><hr><pre>";
	if (urlDir != locUrl && urlDir != "/") {
		std::string parent = urlDir.substr(0, urlDir.rfind('/', urlDir.length() - 2) + 1);
		page << "<a href=\"" << urlEncodePath(parent) << "\">../</a>\n";
	}
	for (size_t i = 0; i < names.size(); ++i) {
		struct stat st;
		std::string suffix;
		if (stat((dirPath + "/" + names[i]).c_str(), &st) == 0 && S_ISDIR(st.st_mode))
			suffix = "/";
		page << "<a href=\"" << urlEncodePath(urlDir + names[i]) << suffix << "\">"
			<< htmlEscape(names[i]) << suffix << "</a>\n";
	}
	page << "</pre><hr></body></html>";
	setStatus(200);
	body = page.str();
	contentType = "text/html; charset=utf-8";
}

// Keeps only the last path component; rejects empty, ".", ".." and control characters.
static bool safeFileName(const std::string &raw, std::string &name) {
	size_t cut = raw.find_last_of("/\\");
	name = (cut == std::string::npos) ? raw : raw.substr(cut + 1);
	if (name.empty() || name == "." || name == "..")
		return (false);
	for (size_t i = 0; i < name.length(); ++i) {
		unsigned char c = name[i];
		if (c < 0x20 || c == 0x7f)
			return (false);
	}
	return (true);
}

// Creates dir/name without overwriting: name_1.ext, name_2.ext... when it already exists.
static int createUniqueFile(const std::string &dir, const std::string &name, std::string &savedName) {
	size_t dot = name.rfind('.');
	if (dot == 0 || dot == std::string::npos)
		dot = name.length();
	std::string stem = name.substr(0, dot);
	std::string ext = name.substr(dot);
	for (int i = 0; i < 10000; ++i) {
		std::ostringstream candidate;
		candidate << stem;
		if (i > 0)
			candidate << "_" << i;
		candidate << ext;
		std::string path = dir + "/" + candidate.str();
		struct stat st;
		if (stat(path.c_str(), &st) == 0)
			continue;
		int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
		if (fd >= 0)
			savedName = candidate.str();
		return (fd);
	}
	return (-1);
}

// Sends every file of a multipart form to the FileQueue (writes happen through poll()).
class UploadSink : public MultipartSink {
public:
	UploadSink(const std::string &uploadDir, FileQueue &fileQueue) :
		dir(uploadDir), queue(fileQueue), active(false), errorCode(0) {}

	bool beginPart(const std::string &fileName) {
		if (fileName.empty())
			return (true);
		std::string name;
		if (!safeFileName(fileName, name)) {
			errorCode = 400;
			return (false);
		}
		return (open(name));
	}

	bool open(const std::string &name) {
		int fd = createUniqueFile(dir, name, currentName);
		if (fd < 0) {
			errorCode = 500;
			return (false);
		}
		queue.start(fd, dir + "/" + currentName, true);
		active = true;
		return (true);
	}

	bool partData(const char *data, size_t len) {
		if (active)
			queue.append(data, len);
		return (true);
	}

	bool endPart() {
		if (!active)
			return (true);
		queue.finish();
		saved.push_back(currentName);
		active = false;
		return (true);
	}

	std::string dir;
	FileQueue &queue;
	bool active;
	int errorCode;
	std::string currentName;
	std::vector<std::string> saved;

private:
	UploadSink(const UploadSink &other);
	UploadSink &operator=(const UploadSink &other);
};

HttpResponse::~HttpResponse() {
	delete parser;
	delete uploadSink;
}

static std::string newUploadName() {
	static unsigned long counter = 0;
	std::ostringstream name;
	name << "upload_" << SocketUtils::getCurrentTime() << "_" << ++counter;
	return (name.str());
}

// Uploads go to upload_store: each file of a multipart form, or the raw body under the last
// component of the URL (a generated name when the URL is the location itself).
bool HttpResponse::beginUpload(const HttpRequest &req, const ServerConfig &serverConfig, FileQueue &queue) {
	std::string type = req.getHeader("Content-Type");
	uploadSink = new UploadSink(location->getUploadStore(), queue);
	if (toLower(type).compare(0, 19, "multipart/form-data") == 0) {
		std::string boundary = MultipartParser::extractBoundary(type);
		if (boundary.empty()) {
			setErrorResponse(400, &serverConfig);
			return (false);
		}
		parser = new MultipartParser(boundary, *uploadSink);
		return (true);
	}
	std::string name;
	std::string urlPath = stripTrailingSlash(req.getPath());
	if (urlPath == stripTrailingSlash(location->getPath()))
		name = newUploadName();
	else if (!safeFileName(urlPath, name)) {
		setErrorResponse(400, &serverConfig);
		return (false);
	}
	if (!uploadSink->open(name)) {
		setErrorResponse(500, &serverConfig);
		return (false);
	}
	return (true);
}

// Returns false when the multipart body is malformed; the rest of the body is then ignored.
bool HttpResponse::feedUpload(const char *data, size_t len) {
	if (parser)
		return (parser->feed(data, len));
	return (uploadSink->partData(data, len));
}

void HttpResponse::endUpload() {
	if (!parser)
		uploadSink->endPart();
}

void HttpResponse::finishUpload(const ServerConfig &serverConfig) {
	if (uploadSink->errorCode != 0 || (parser && (!parser->isFinished() || uploadSink->saved.empty()))) {
		uploadSink->queue.abort();
		setErrorResponse(uploadSink->errorCode ? uploadSink->errorCode : 400, &serverConfig);
		return;
	}
	std::string locUrl = location->getPath();
	if (locUrl[locUrl.length() - 1] != '/')
		locUrl += "/";
	setStatus(201);
	redirectUrl = urlEncodePath(locUrl + uploadSink->saved[0]);
	body = "<html><body><h1>Created</h1><ul>";
	for (size_t i = 0; i < uploadSink->saved.size(); ++i)
		body += "<li><a href=\"" + urlEncodePath(locUrl + uploadSink->saved[i]) + "\">" + htmlEscape(uploadSink->saved[i]) + "</a></li>";
	body += "</ul></body></html>";
}

void HttpResponse::handleDelete(const ServerConfig &serverConfig, const std::string &targetFile) {
	struct stat st;
	if (stat(targetFile.c_str(), &st) != 0) {
		setErrorResponse(404, &serverConfig);
		return;
	}
	size_t slash = targetFile.rfind('/');
	std::string parent = (slash == std::string::npos) ? "." : targetFile.substr(0, slash + 1);
	if (S_ISDIR(st.st_mode) || access(parent.c_str(), W_OK | X_OK) != 0) {
		setErrorResponse(403, &serverConfig);
		return;
	}
	if (std::remove(targetFile.c_str()) != 0) {
		setErrorResponse(500, &serverConfig);
		return;
	}
	setStatus(200);
	body = "<html><body><h1>File Deleted Successfully</h1></body></html>";
	contentType = "text/html; charset=utf-8";
}

void HttpResponse::addCookie(const std::string &cookie) {
	cookies.push_back(cookie);
}

void HttpResponse::setSessionData(std::map<std::string, std::map<std::string, std::string> > &sessions, const std::string &sessionId, const std::string &key, const std::string &value) {
	sessions[sessionId][key] = value;
}

const std::string &HttpResponse::getSessionData(const std::map<std::string, std::map<std::string, std::string> > &sessions, const std::string &sessionId, const std::string &key) const {
	static std::string emptyStr = "";
	std::map<std::string, std::map<std::string, std::string> >::const_iterator it = sessions.find(sessionId);
	if (it == sessions.end())
		return (emptyStr);
	std::map<std::string, std::string>::const_iterator dataIt = it->second.find(key);
	if (dataIt == it->second.end())
		return (emptyStr);
	return (dataIt->second);
}
