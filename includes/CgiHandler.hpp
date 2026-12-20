#ifndef CGIHANDLER_HPP
# define CGIHANDLER_HPP

# include "SocketUtils.hpp"
# include "HttpRequest.hpp"
# include <string>
# include <vector>
# include <sys/types.h>

struct CgiContext {
	std::string scriptName;
	std::string pathInfo;
	std::string serverName;
	std::string serverPort;
	std::string remoteAddr;
	std::vector<int> fdsToClose;
};

struct CgiProcess {
	pid_t pid;
	int pipeOut;
	bool valid;
};

class HttpResponse;

class CgiHandler {
public:
	CgiHandler();
	~CgiHandler();

	static CgiProcess startCgi(const std::string &cgiPath, const std::string &scriptFile,
		const HttpRequest &req, const std::string &reqBodyPath, size_t bodySize, const CgiContext &ctx);
	static bool findHeaderEnd(const std::string &output, size_t &headerEnd, size_t &bodyStart);
	static bool applyHeaders(const std::string &headerBlock, HttpResponse &res);
	static void buildEnvp(const HttpRequest &req, const std::string &scriptFile,
		std::vector<char *> &envp, size_t bodySize, const CgiContext &ctx);
	static void freeEnvp(std::vector<char *> &envp);

private:
	CgiHandler(const CgiHandler &other);
	CgiHandler &operator=(const CgiHandler &other);
};

#endif
