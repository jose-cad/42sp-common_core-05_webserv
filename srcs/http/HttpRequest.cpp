#include "HttpRequest.hpp"
#include <sstream>
#include <vector>
#include <cctype>

HttpRequest::HttpRequest(const std::string &rawData) {
	method = "";
	path = "";
	query = "";
	target = "";
	version = "";
	errorCode = 400;
	size_t headerEnd = rawData.find("\r\n\r\n");
	std::string headerPart;
	if (headerEnd != std::string::npos) {
		headerPart = rawData.substr(0, headerEnd);
	}
	else
		headerPart = rawData;
	std::istringstream stream(headerPart);
	std::string line;
	if (std::getline(stream, line)) {
		if (!line.empty() && line[line.length() - 1] == '\r')
			line.erase(line.length() - 1);
		parseRequestLine(line);
	}
	while (errorCode == 0 && std::getline(stream, line)) {
		if (!line.empty() && line[line.length() - 1] == '\r')
			line.erase(line.length() - 1);
		parseHeader(line);
	}
	if (errorCode == 0 && version == "HTTP/1.1" && !hasHeader("host"))
		errorCode = 400;
}

HttpRequest::~HttpRequest() {}

static int hexValue(char c) {
	if (c >= '0' && c <= '9')
		return (c - '0');
	if (c >= 'a' && c <= 'f')
		return (c - 'a' + 10);
	if (c >= 'A' && c <= 'F')
		return (c - 'A' + 10);
	return (-1);
}

// Decodes %XX sequences; malformed escapes and %00 make the path invalid.
static bool decodePath(const std::string &raw, std::string &decoded) {
	decoded.clear();
	for (size_t i = 0; i < raw.length(); ++i) {
		if (raw[i] != '%') {
			decoded += raw[i];
			continue;
		}
		if (i + 2 >= raw.length())
			return (false);
		int high = hexValue(raw[i + 1]);
		int low = hexValue(raw[i + 2]);
		if (high < 0 || low < 0 || (high == 0 && low == 0))
			return (false);
		decoded += static_cast<char>(high * 16 + low);
		i += 2;
	}
	return (true);
}

static std::string sanitizePath(const std::string &path) {
	std::string result;
	std::vector<std::string> parts;
	size_t pos = 0;
	while (pos < path.length()) {
		size_t nextPos = path.find('/', pos);
		if (nextPos == std::string::npos) {
			parts.push_back(path.substr(pos));
			break;
		}
		if (nextPos > pos)
			parts.push_back(path.substr(pos, nextPos - pos));
		pos = nextPos + 1;
	}
	std::vector<std::string> safeParts;
	for (size_t i = 0; i < parts.size(); ++i) {
		if (parts[i] == "." || parts[i].empty())
			continue;
		else if (parts[i] == "..") {
			if (!safeParts.empty())
				safeParts.pop_back();
		}
		else {
			safeParts.push_back(parts[i]);
		}
	}
	if (safeParts.empty())
		result = "/";
	else {
		for (size_t i = 0; i < safeParts.size(); ++i) {
			result += "/" + safeParts[i];
		}
		if (path.length() > 1 && path[path.length() - 1] == '/')
			result += "/";
	}
	return (result);
}

static std::string toLower(const std::string &str) {
	std::string result = str;
	for (size_t i = 0; i < result.length(); ++i)
		result[i] = std::tolower(static_cast<unsigned char>(result[i]));
	return (result);
}

// Sets errorCode: 400 malformed line, 414 target over MAX_TARGET, 505 version other than 1.0/1.1.
void HttpRequest::parseRequestLine(const std::string &line) {
	std::istringstream stream(line);
	std::string tempMethod, tempUri, tempVersion;
	if (!(stream >> tempMethod >> tempUri >> tempVersion))
		return;
	std::string extraToken;
	if (stream >> extraToken)
		return;
	if (tempMethod.empty() || tempMethod.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::string::npos)
		return;
	if (tempUri.length() > MAX_TARGET) {
		errorCode = 414;
		return;
	}
	if (tempUri.empty() || tempUri[0] != '/')
		return;
	if (tempVersion.length() != 8 || tempVersion.compare(0, 5, "HTTP/") != 0
		|| !std::isdigit(tempVersion[5]) || tempVersion[6] != '.' || !std::isdigit(tempVersion[7]))
		return;
	if (tempVersion != "HTTP/1.1" && tempVersion != "HTTP/1.0") {
		errorCode = 505;
		return;
	}
	size_t queryPos = tempUri.find('?');
	std::string decodedPath;
	if (!decodePath(tempUri.substr(0, queryPos), decodedPath))
		return;
	method = tempMethod;
	target = tempUri;
	path = sanitizePath(decodedPath);
	if (queryPos != std::string::npos)
		query = tempUri.substr(queryPos + 1);
	version = tempVersion;
	errorCode = 0;
}

// Header names are stored in lowercase; a line without a valid name makes the request invalid.
void HttpRequest::parseHeader(const std::string &line) {
	size_t colon = line.find(':');
	if (colon == std::string::npos || colon == 0
		|| line.find_first_of(" \t") < colon) {
		errorCode = 400;
		return;
	}
	std::string key = toLower(line.substr(0, colon));
	std::string value = line.substr(colon + 1);
	size_t start = value.find_first_not_of(" \t");
	size_t end = value.find_last_not_of(" \t");
	if (start == std::string::npos)
		value = "";
	else
		value = value.substr(start, end - start + 1);
	if (headers.count(key) && (key == "content-length" || key == "host")
		&& headers[key] != value) {
		errorCode = 400;
		return;
	}
	headers[key] = value;
}

const std::string &HttpRequest::getMethod() const {
	return (method);
}

const std::string &HttpRequest::getPath() const {
	return (path);
}

const std::string &HttpRequest::getQuery() const {
	return (query);
}

const std::string &HttpRequest::getTarget() const {
	return (target);
}

const std::string &HttpRequest::getVersion() const {
	return (version);
}

const std::map<std::string, std::string> &HttpRequest::getHeaders() const {
	return (headers);
}

bool HttpRequest::isValid() const {
	return (errorCode == 0);
}

int HttpRequest::getErrorCode() const {
	return (errorCode);
}

bool HttpRequest::hasHeader(const std::string &name) const {
	return (headers.find(toLower(name)) != headers.end());
}

std::string HttpRequest::getHeader(const std::string &name) const {
	std::map<std::string, std::string>::const_iterator it = headers.find(toLower(name));
	if (it == headers.end())
		return ("");
	return (it->second);
}

std::string HttpRequest::getCookie(const std::string &name) const {
	std::map<std::string, std::string>::const_iterator it = headers.find("cookie");
	if (it == headers.end())
		return ("");
	std::string cookieHeader = it->second;
	size_t pos = 0;
	while (pos < cookieHeader.length()) {
		size_t semiPos = cookieHeader.find(';', pos);
		if (semiPos == std::string::npos)
			semiPos = cookieHeader.length();
		std::string cookie = cookieHeader.substr(pos, semiPos - pos);
		size_t eqPos = cookie.find('=');
		if (eqPos != std::string::npos) {
			std::string cookieName = cookie.substr(0, eqPos);
			size_t start = cookieName.find_first_not_of(" \t");
			if (start != std::string::npos)
				cookieName = cookieName.substr(start);
			size_t end = cookieName.find_last_not_of(" \t");
			if (end != std::string::npos)
				cookieName = cookieName.substr(0, end + 1);
			if (cookieName == name) {
				std::string cookieValue = cookie.substr(eqPos + 1);
				start = cookieValue.find_first_not_of(" \t");
				if (start != std::string::npos)
					cookieValue = cookieValue.substr(start);
				return (cookieValue);
			}
		}
		pos = semiPos + 1;
	}
	return ("");
}
