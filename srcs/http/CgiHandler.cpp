#include <cstdio>
#include "CgiHandler.hpp"
#include "HttpResponse.hpp"
#include <csignal>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <cctype>

CgiHandler::CgiHandler() {}
CgiHandler::~CgiHandler() {}

void CgiHandler::freeEnvp(std::vector<char *> &envp) {
	for (size_t i = 0; i < envp.size(); ++i) {
		if (envp[i])
			delete[] envp[i];
	}
	envp.clear();
}

static bool pushEnv(std::vector<char *> &envp, const std::string &str) {
	char *dup = new char[str.length() + 1];
	if (!dup)
		return (false);
	std::strcpy(dup, str.c_str());
	envp.push_back(dup);
	return (true);
}

void CgiHandler::buildEnvp(const HttpRequest &req, const std::string &scriptFile, std::vector<char *> &envp, size_t bodySize, const CgiContext &ctx) {
	std::vector<std::string> vars;
	vars.push_back("GATEWAY_INTERFACE=CGI/1.1");
	vars.push_back("SERVER_PROTOCOL=" + req.getVersion());
	vars.push_back("SERVER_SOFTWARE=webserv/1.0");
	vars.push_back("SERVER_NAME=" + ctx.serverName);
	vars.push_back("SERVER_PORT=" + ctx.serverPort);
	vars.push_back("REQUEST_METHOD=" + req.getMethod());
	vars.push_back("REQUEST_URI=" + req.getTarget());
	vars.push_back("QUERY_STRING=" + req.getQuery());
	vars.push_back("SCRIPT_NAME=" + ctx.scriptName);
	vars.push_back("SCRIPT_FILENAME=" + scriptFile);
	vars.push_back("PATH_INFO=" + ctx.pathInfo);
	vars.push_back("REMOTE_ADDR=" + ctx.remoteAddr);
	vars.push_back("REDIRECT_STATUS=200");
	if (bodySize > 0 || req.hasHeader("Content-Length") || req.hasHeader("Transfer-Encoding")) {
		std::ostringstream cl;
		cl << "CONTENT_LENGTH=" << bodySize;
		vars.push_back(cl.str());
	}
	if (req.hasHeader("Content-Type"))
		vars.push_back("CONTENT_TYPE=" + req.getHeader("Content-Type"));
	const std::map<std::string, std::string> &headers = req.getHeaders();
	for (std::map<std::string, std::string>::const_iterator it = headers.begin();
		it != headers.end(); ++it) {
		const std::string &key = it->first;
		if (key == "content-type" || key == "content-length" || key == "transfer-encoding")
			continue;
		std::string envName = "HTTP_";
		for (size_t i = 0; i < key.length(); ++i) {
			char c = key[i];
			if (c == '-')
				envName += '_';
			else
				envName += std::toupper(static_cast<unsigned char>(c));
		}
		vars.push_back(envName + "=" + it->second);
	}
	for (size_t i = 0; i < vars.size(); ++i) {
		if (!pushEnv(envp, vars[i])) {
			freeEnvp(envp);
			return;
		}
	}
	envp.push_back(NULL);
}

static char *duplicate(const std::string &str) {
	char *copy = new char[str.length() + 1];
	std::strcpy(copy, str.c_str());
	return (copy);
}

// Child side of startCgi: never returns. Runs the interpreter inside the script's directory
// so relative paths in the script work. With a relative script path (no valid PWD) the
// script becomes its base name and a relative interpreter is rewritten from that directory.
static void execCgiChild(const std::string &cgiPath, const std::string &scriptFile,
	int pipeWrite, const std::string &reqBodyPath, const CgiContext &ctx, std::vector<char *> &envp) {
	for (size_t i = 0; i < ctx.fdsToClose.size(); ++i)
		close(ctx.fdsToClose[i]);
	int bodyFd = -1;
	if (!reqBodyPath.empty())
		bodyFd = open(reqBodyPath.c_str(), O_RDONLY);
	if (bodyFd < 0)
		bodyFd = open("/dev/null", O_RDONLY);
	if (bodyFd >= 0) {
		dup2(bodyFd, STDIN_FILENO);
		close(bodyFd);
	}
	dup2(pipeWrite, STDOUT_FILENO);
	close(pipeWrite);
	size_t slash = scriptFile.rfind('/');
	std::string dir = (slash == std::string::npos) ? "." : scriptFile.substr(0, slash);
	if (dir.empty())
		dir = "/";
	std::string script = scriptFile;
	std::string interpreter = cgiPath;
	if (scriptFile[0] != '/') {
		script = scriptFile.substr(slash == std::string::npos ? 0 : slash + 1);
		if (interpreter[0] != '/') {
			std::string prefix;
			std::istringstream parts(dir);
			std::string part;
			while (std::getline(parts, part, '/')) {
				if (!part.empty() && part != ".")
					prefix += "../";
			}
			interpreter = prefix + interpreter;
		}
	}
	if (chdir(dir.c_str()) == 0) {
		char *argv[] = { duplicate(interpreter), duplicate(script), NULL };
		execve(interpreter.c_str(), argv, &envp[0]);
		delete[] argv[0];
		delete[] argv[1];
	}
	write(STDOUT_FILENO, "Status: 500\r\n\r\n", 15);
	CgiHandler::freeEnvp(envp);
	std::exit(1);
}

CgiProcess CgiHandler::startCgi(const std::string &cgiPath, const std::string &scriptFile,
	const HttpRequest &req, const std::string &reqBodyPath, size_t bodySize, const CgiContext &ctx) {
	CgiProcess proc;
	proc.valid = false;
	proc.pid = -1;
	proc.pipeOut = -1;
	int pipeOut[2];
	if (pipe(pipeOut) < 0)
		return (proc);
	std::vector<char *> envp;
	buildEnvp(req, scriptFile, envp, bodySize, ctx);
	if (envp.empty()) {
		close(pipeOut[0]);
		close(pipeOut[1]);
		return (proc);
	}
	pid_t pid = fork();
	if (pid < 0) {
		close(pipeOut[0]);
		close(pipeOut[1]);
		freeEnvp(envp);
		return (proc);
	}
	if (pid == 0) {
		close(pipeOut[0]);
		execCgiChild(cgiPath, scriptFile, pipeOut[1], reqBodyPath, ctx, envp);
	}
	close(pipeOut[1]);
	freeEnvp(envp);
	if (fcntl(pipeOut[0], F_SETFL, O_NONBLOCK) == -1) {
		close(pipeOut[0]);
		kill(pid, SIGKILL);
		waitpid(pid, NULL, 0);
		return (proc);
	}
	proc.pid = pid;
	proc.pipeOut = pipeOut[0];
	proc.valid = true;
	return (proc);
}

// Locates the blank line that ends the CGI headers ("\r\n\r\n" or "\n\n").
bool CgiHandler::findHeaderEnd(const std::string &output, size_t &headerEnd, size_t &bodyStart) {
	size_t crlf = output.find("\r\n\r\n");
	size_t lf = output.find("\n\n");
	if (crlf == std::string::npos && lf == std::string::npos)
		return (false);
	if (lf == std::string::npos || (crlf != std::string::npos && crlf < lf)) {
		headerEnd = crlf;
		bodyStart = crlf + 4;
	}
	else {
		headerEnd = lf;
		bodyStart = lf + 2;
	}
	return (true);
}

// Copies the CGI headers into the response: Status becomes the status line, Location
// without Status means 302, Content-Length and Connection are recomputed by the server.
// Returns false on a malformed header line.
bool CgiHandler::applyHeaders(const std::string &headerBlock, HttpResponse &res) {
	std::istringstream lines(headerBlock);
	std::string line;
	bool hasStatus = false;
	bool hasLocation = false;
	res.setStatus(200);
	res.setContentType("text/html");
	while (std::getline(lines, line)) {
		if (!line.empty() && line[line.length() - 1] == '\r')
			line.erase(line.length() - 1);
		if (line.empty())
			continue;
		size_t colon = line.find(':');
		if (colon == std::string::npos || colon == 0)
			return (false);
		std::string name = line.substr(0, colon);
		std::string lower = name;
		for (size_t i = 0; i < lower.length(); ++i)
			lower[i] = std::tolower(static_cast<unsigned char>(lower[i]));
		size_t start = line.find_first_not_of(" \t", colon + 1);
		std::string value = (start == std::string::npos) ? "" : line.substr(start);
		if (lower == "status") {
			std::istringstream statusStream(value);
			int code;
			if (!(statusStream >> code) || code < 100 || code > 599)
				return (false);
			std::string reason;
			std::getline(statusStream, reason);
			size_t reasonStart = reason.find_first_not_of(" \t");
			res.setStatus(code, reasonStart == std::string::npos ? "" : reason.substr(reasonStart));
			hasStatus = true;
		}
		else if (lower == "content-type")
			res.setContentType(value);
		else if (lower != "content-length" && lower != "connection") {
			if (lower == "location")
				hasLocation = true;
			res.addHeader(name, value);
		}
	}
	if (hasLocation && !hasStatus)
		res.setStatus(302);
	return (true);
}
