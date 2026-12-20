#include "Client.hpp"
#include "HttpRequest.hpp"
#include <cstdio>
#include <sstream>
#include <unistd.h>

Client::Client(int socketFd, int listenFd, unsigned long clientId, const std::string &addr) :
	fd(socketFd),
	serverFd(listenFd),
	id(clientId),
	remoteAddr(addr),
	state(READING_HEADERS),
	lastActivity(SocketUtils::getCurrentTime()),
	timedOut(false),
	inputClosed(false),
	request(NULL),
	server(NULL),
	response(NULL),
	bodyAction(HttpResponse::BODY_NONE),
	contentLength(0),
	chunked(false),
	framingKnown(false),
	bodyReceived(0),
	uploadFailed(false),
	cgiPid(-1),
	cgiPipe(-1),
	cgiLastOutput(0),
	cgiPipeClosed(false),
	cgiExited(false),
	cgiStatus(0),
	cgiReadError(false),
	cgiHeadersDone(false),
	cgiBodySize(0),
	sendOffset(0),
	responseFd(-1),
	responseRemaining(0),
	responseReady(false),
	chunkState(CHUNK_SIZE),
	chunkRemaining(0)
	{}

Client::~Client() {
	files.abort();
	if (responseFd >= 0)
		close(responseFd);
	if (cgiPipe >= 0)
		close(cgiPipe);
	if (!reqTmpPath.empty())
		std::remove(reqTmpPath.c_str());
	if (!cgiTmpPath.empty())
		std::remove(cgiTmpPath.c_str());
	delete request;
	delete response;
}

std::string Client::makeTempPath(const std::string &prefix) {
	static unsigned long counter = 0;
	std::ostringstream name;
	name << "/tmp/webserv_" << prefix << "_" << SocketUtils::getCurrentTime() << "_" << ++counter;
	return (name.str());
}

// Appends to out the body bytes contained in data (Content-Length or chunked framing).
Client::BodyStatus Client::decodeBody(const char *data, size_t len, std::string &out) {
	if (chunked)
		return (decodeChunked(data, len, out));
	size_t missing = contentLength - bodyReceived;
	size_t take = len < missing ? len : missing;
	out.append(data, take);
	bodyReceived += take;
	return (bodyReceived == contentLength ? BODY_DONE : BODY_PARTIAL);
}

static bool parseChunkSize(const std::string &line, size_t &size) {
	std::string hex = line.substr(0, line.find(';'));
	size_t end = hex.find_last_not_of(" \t");
	if (end == std::string::npos)
		return (false);
	hex.erase(end + 1);
	if (hex.empty() || hex.length() > 15 || hex.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
		return (false);
	std::istringstream stream(hex);
	stream >> std::hex >> size;
	return (!stream.fail());
}

// Chunked decoder: "<hex size>[;ext]\r\n<data>\r\n" ... "0\r\n" [trailers] "\r\n".
Client::BodyStatus Client::decodeChunked(const char *data, size_t len, std::string &out) {
	size_t pos = 0;
	while (pos < len && chunkState != CHUNK_DONE) {
		if (chunkState == CHUNK_DATA) {
			size_t take = len - pos < chunkRemaining ? len - pos : chunkRemaining;
			out.append(data + pos, take);
			bodyReceived += take;
			chunkRemaining -= take;
			pos += take;
			if (chunkRemaining == 0)
				chunkState = CHUNK_DATA_END;
			continue;
		}
		char c = data[pos++];
		if (c != '\n') {
			chunkLine += c;
			if (chunkLine.length() > 1024)
				return (BODY_ERROR);
			continue;
		}
		if (!chunkLine.empty() && chunkLine[chunkLine.length() - 1] == '\r')
			chunkLine.erase(chunkLine.length() - 1);
		if (chunkState == CHUNK_SIZE) {
			if (!parseChunkSize(chunkLine, chunkRemaining))
				return (BODY_ERROR);
			chunkState = chunkRemaining ? CHUNK_DATA : CHUNK_TRAILER;
		}
		else if (chunkState == CHUNK_DATA_END) {
			if (!chunkLine.empty())
				return (BODY_ERROR);
			chunkState = CHUNK_SIZE;
		}
		else if (chunkLine.empty())
			chunkState = CHUNK_DONE;
		chunkLine.clear();
	}
	return (chunkState == CHUNK_DONE ? BODY_DONE : BODY_PARTIAL);
}

bool Client::hasPendingSend() const {
	return (sendOffset < sendBuffer.length());
}

bool Client::needsFileRead() const {
	return (responseFd >= 0 && responseRemaining > 0 && !hasPendingSend());
}

bool Client::isDone() const {
	return (state == SENDING && responseReady && !hasPendingSend() && responseRemaining == 0);
}

// True while part of the request may still be on its way: the body is not fully read, or
// the headers were rejected before the body framing was known.
bool Client::requestPending() const {
	if (state == READING_BODY)
		return (true);
	if (state != READING_HEADERS)
		return (false);
	return (!framingKnown || chunked || contentLength > 0);
}

void Client::queueResponse(const std::string &data) {
	if (sendOffset == sendBuffer.length()) {
		sendBuffer.clear();
		sendOffset = 0;
	}
	sendBuffer += data;
}

void Client::collectFds(std::vector<int> &fds) const {
	fds.push_back(fd);
	if (cgiPipe >= 0)
		fds.push_back(cgiPipe);
	if (responseFd >= 0)
		fds.push_back(responseFd);
	files.collectFds(fds);
}
