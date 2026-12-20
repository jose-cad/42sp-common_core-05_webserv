#ifndef HTTPRESPONSE_HPP
# define HTTPRESPONSE_HPP

# include "SocketUtils.hpp"
# include "HttpRequest.hpp"
# include "Config.hpp"
# include <string>
# include <vector>
# include <map>
# include <sys/stat.h>

class FileQueue;
class UploadSink;
class MultipartParser;

typedef std::map<std::string, std::map<std::string, std::string> > SessionMap;

class HttpResponse {
public:
	enum BodyAction { BODY_NONE, BODY_CGI, BODY_UPLOAD, BODY_MEMORY, BODY_DISCARD };
	static const size_t MEMORY_BODY_LIMIT = 4096;

	HttpResponse();
	~HttpResponse();

	BodyAction begin(const HttpRequest &req, const ServerConfig &serverConfig, SessionMap &sessions, size_t contentLength, FileQueue &queue);
	bool feedUpload(const char *data, size_t len);
	void endUpload();
	void finish(const HttpRequest &req, const ServerConfig &serverConfig, SessionMap &sessions, const std::string &bodyHead, size_t bodySize);
	size_t getMaxBodySize() const;
	void setErrorResponse(int code, const ServerConfig *srv = NULL);

	std::string buildResponseString() const;
	std::string buildResponseHeader() const;

	void setStatus(int code);
	void setStatus(int code, const std::string &reason);
	void setContentType(const std::string &type);
	void addHeader(const std::string &name, const std::string &value);
	void setFileBody(const std::string &path, size_t size);
	static std::string reasonPhrase(int code);

	bool getIsFileResponse() const;
	const std::string &getFilePath() const;
	size_t getFileSize() const;

	const std::string &getCgiScriptPath() const;
	const std::string &getCgiExecPath() const;
	const std::string &getCgiScriptName() const;
	const std::string &getCgiPathInfo() const;

	void addCookie(const std::string &cookie);
	void setSessionData(std::map<std::string, std::map<std::string, std::string> > &sessions, const std::string &sessionId, const std::string &key, const std::string &value);
	const std::string &getSessionData(const std::map<std::string, std::map<std::string, std::string> > &sessions, const std::string &sessionId, const std::string &key) const;

private:
	std::string statusCode;
	std::string statusMessage;
	std::string body;
	std::string contentType;
	std::string redirectUrl;
	std::vector<std::string> cookies;
	std::vector<std::pair<std::string, std::string> > extraHeaders;

	bool isFileResponse;
	std::string filePath;
	size_t fileSize;

	std::string cgiScriptPath;
	std::string cgiExecPath;
	std::string cgiScriptName;
	std::string cgiPathInfo;

	BodyAction action;
	size_t maxBodySize;
	const LocationConfig *location;
	UploadSink *uploadSink;
	MultipartParser *parser;

	bool handleSession(const HttpRequest &req, SessionMap &sessions);
	void finishSessionLogin(SessionMap &sessions, const std::string &reqBody);
	void handleGet(const HttpRequest &req, const ServerConfig &serverConfig, const std::string &targetFile, const LocationConfig *matchedLoc);
	void handleDelete(const ServerConfig &serverConfig, const std::string &targetFile);
	bool beginUpload(const HttpRequest &req, const ServerConfig &serverConfig, FileQueue &queue);
	void finishUpload(const ServerConfig &serverConfig);
	void serveFile(const ServerConfig &serverConfig, const std::string &path, const struct stat &fileStat);
	void listDirectory(const HttpRequest &req, const ServerConfig &serverConfig, const std::string &dirPath, const LocationConfig *matchedLoc);

	HttpResponse(const HttpResponse &other);
	HttpResponse &operator=(const HttpResponse &other);
};

#endif
