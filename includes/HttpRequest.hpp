#ifndef HTTPREQUEST_HPP
# define HTTPREQUEST_HPP

# include <string>
# include <map>

class HttpRequest {
public:
	HttpRequest(const std::string &rawData);
	~HttpRequest();

	const std::string &getMethod() const;
	const std::string &getPath() const;
	const std::string &getQuery() const;
	const std::string &getTarget() const;
	const std::string &getVersion() const;
	const std::map<std::string, std::string> &getHeaders() const;
	bool isValid() const;
	int getErrorCode() const;
	bool hasHeader(const std::string &name) const;
	std::string getHeader(const std::string &name) const;
	std::string getCookie(const std::string &name) const;

private:
	std::string method;
	std::string path;
	std::string query;
	std::string target;
	std::string version;
	std::map<std::string, std::string> headers;
	int errorCode;
	static const size_t MAX_TARGET = 8192;

	void parseRequestLine(const std::string &line);
	void parseHeader(const std::string &line);

	HttpRequest(const HttpRequest &other);
	HttpRequest &operator=(const HttpRequest &other);
};

#endif
