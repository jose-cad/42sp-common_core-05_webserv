#ifndef CLIENT_HPP
# define CLIENT_HPP

# include "SocketUtils.hpp"
# include "FileQueue.hpp"
# include "HttpResponse.hpp"
# include <string>
# include <vector>
# include <sys/types.h>
# include <ctime>

class HttpRequest;
class ServerConfig;

// One connection. The WebServ drives it through the states below; every read or write on
// its socket, its files and its CGI pipe happens in WebServ after poll().
class Client {
public:
	enum State {
		READING_HEADERS,
		READING_BODY,
		FLUSHING_BODY,
		CGI_RUNNING,
		SENDING
	};
	enum BodyStatus { BODY_PARTIAL, BODY_DONE, BODY_ERROR };

	static const size_t MAX_HEADER_SIZE = 16384;
	static const time_t CGI_TIMEOUT = 30;

	Client(int fd, int serverFd, unsigned long id, const std::string &remoteAddr);
	~Client();

	int fd;
	int serverFd;
	unsigned long id;
	std::string remoteAddr;
	State state;
	time_t lastActivity;
	bool timedOut;
	bool inputClosed;

	std::string headerBuffer;
	HttpRequest *request;
	const ServerConfig *server;
	HttpResponse *response;
	HttpResponse::BodyAction bodyAction;

	size_t contentLength;
	bool chunked;
	bool framingKnown;
	size_t bodyReceived;
	std::string bodyHead;
	bool uploadFailed;
	FileQueue files;
	std::string reqTmpPath;

	pid_t cgiPid;
	int cgiPipe;
	time_t cgiLastOutput;
	bool cgiPipeClosed;
	bool cgiExited;
	int cgiStatus;
	bool cgiReadError;
	bool cgiHeadersDone;
	std::string cgiHeaderBuffer;
	std::string cgiTmpPath;
	size_t cgiBodySize;

	std::string sendBuffer;
	size_t sendOffset;
	int responseFd;
	size_t responseRemaining;
	bool responseReady;

	BodyStatus decodeBody(const char *data, size_t len, std::string &out);
	bool hasPendingSend() const;
	bool needsFileRead() const;
	bool isDone() const;
	bool requestPending() const;
	void queueResponse(const std::string &data);
	void collectFds(std::vector<int> &fds) const;
	static std::string makeTempPath(const std::string &prefix);

private:
	enum ChunkState { CHUNK_SIZE, CHUNK_DATA, CHUNK_DATA_END, CHUNK_TRAILER, CHUNK_DONE };

	ChunkState chunkState;
	size_t chunkRemaining;
	std::string chunkLine;

	BodyStatus decodeChunked(const char *data, size_t len, std::string &out);

	Client(const Client &other);
	Client &operator=(const Client &other);
};

#endif
