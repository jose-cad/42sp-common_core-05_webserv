#include "WebServ.hpp"
#include "SocketUtils.hpp"
#include "HttpRequest.hpp"
#include "HttpResponse.hpp"
#include "CgiHandler.hpp"
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <cctype>
#include <sys/socket.h>
#include <netinet/in.h>
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>

volatile sig_atomic_t WebServ::isRunning = 1;

void WebServ::signalHandler(int) {
	isRunning = 0;
}

WebServ::WebServ(Config &c) : config(c), nextClientId(0) {}

// Shutdown: kills the CGIs still running and lets each Client remove its temporary files.
WebServ::~WebServ() {
	for (std::map<int, Client *>::iterator it = clients.begin(); it != clients.end(); ++it) {
		if (it->second->cgiPid > 0) {
			kill(it->second->cgiPid, SIGKILL);
			waitpid(it->second->cgiPid, NULL, 0);
		}
		close(it->first);
		delete it->second;
	}
	for (std::map<int, ListenAddress>::iterator it = serverSockets.begin(); it != serverSockets.end(); ++it)
		close(it->first);
}

// One listening socket per distinct host:port; any failure is fatal.
void WebServ::setupServers() {
	const std::vector<ServerConfig> &servers = config.getServers();
	for (size_t i = 0; i < servers.size(); ++i) {
		const std::vector<ListenAddress> &listens = servers[i].getListens();
		for (size_t j = 0; j < listens.size(); ++j) {
			bool opened = false;
			for (std::map<int, ListenAddress>::iterator it = serverSockets.begin(); it != serverSockets.end(); ++it) {
				if (it->second.addr == listens[j].addr && it->second.port == listens[j].port)
					opened = true;
			}
			if (opened)
				continue;
			std::ostringstream where;
			where << listens[j].host << ":" << listens[j].port;
			int listenFd;
			try {
				listenFd = SocketUtils::createListeningSocket(listens[j].addr, listens[j].port);
			}
			catch (const std::exception &e) {
				throw std::runtime_error(where.str() + ": " + e.what());
			}
			serverSockets[listenFd] = listens[j];
			std::cout << "Server listening on " << where.str() << std::endl;
		}
	}
}

void WebServ::addSlot(std::vector<struct pollfd> &pollfds, std::vector<Slot> &slots, int fd, short events, SlotType type, const Client *client) {
	struct pollfd pfd;
	pfd.fd = fd;
	pfd.events = events;
	pfd.revents = 0;
	pollfds.push_back(pfd);
	Slot slot;
	slot.type = type;
	slot.clientFd = client ? client->fd : fd;
	slot.clientId = client ? client->id : 0;
	slots.push_back(slot);
}

// The poll set is rebuilt from the state of every connection at each turn of the loop:
// sockets, CGI pipes and regular files are only touched after poll() reports them ready.
// Also lists the clients whose CGI closed its output but has not exited yet.
void WebServ::buildPollSet(std::vector<struct pollfd> &pollfds, std::vector<Slot> &slots, std::vector<int> &waitingCgi) {
	pollfds.clear();
	slots.clear();
	waitingCgi.clear();
	for (std::map<int, ListenAddress>::iterator it = serverSockets.begin(); it != serverSockets.end(); ++it)
		addSlot(pollfds, slots, it->first, POLLIN, SLOT_LISTEN, NULL);
	for (std::map<int, Client *>::iterator it = clients.begin(); it != clients.end(); ++it) {
		Client &c = *it->second;
		if (c.state == Client::CGI_RUNNING && c.cgiPipeClosed && !c.cgiExited)
			waitingCgi.push_back(c.fd);
		short events = 0;
		if (c.hasPendingSend())
			events |= POLLOUT;
		if (!c.inputClosed && (c.state == Client::READING_HEADERS || c.state == Client::SENDING
			|| (c.state == Client::READING_BODY && !c.files.full())))
			events |= POLLIN;
		addSlot(pollfds, slots, c.fd, events, SLOT_CLIENT, &c);
		if (c.files.pendingFd() >= 0)
			addSlot(pollfds, slots, c.files.pendingFd(), POLLOUT, SLOT_FILE_WRITE, &c);
		if (c.needsFileRead())
			addSlot(pollfds, slots, c.responseFd, POLLIN, SLOT_FILE_READ, &c);
		if (c.cgiPipe >= 0 && !c.files.full())
			addSlot(pollfds, slots, c.cgiPipe, POLLIN, SLOT_CGI_PIPE, &c);
	}
}

// Timeouts are checked once per second (the clock resolution); while some CGI closed its
// output without exiting, poll() wakes up every 10 ms to reap it with waitpid(WNOHANG).
void WebServ::run() {
	std::vector<struct pollfd> pollfds;
	std::vector<Slot> slots;
	std::vector<int> waitingCgi;
	time_t lastTimeoutCheck = 0;
	while (isRunning) {
		buildPollSet(pollfds, slots, waitingCgi);
		int ret = poll(&pollfds[0], pollfds.size(), waitingCgi.empty() ? 1000 : 10);
		if (ret < 0)
			continue;
		for (size_t i = 0; i < pollfds.size(); ++i) {
			if (pollfds[i].revents == 0)
				continue;
			try {
				handleEvent(pollfds[i], slots[i]);
			}
			catch (const std::exception &e) {
				std::cerr << "Error while handling a connection: " << e.what() << std::endl;
				handleFailure(slots[i]);
			}
		}
		for (size_t i = 0; i < waitingCgi.size(); ++i) {
			std::map<int, Client *>::iterator it = clients.find(waitingCgi[i]);
			if (it == clients.end())
				continue;
			Client *client = it->second;
			Slot slot;
			slot.type = SLOT_CLIENT;
			slot.clientFd = waitingCgi[i];
			slot.clientId = client->id;
			try {
				progress(*client);
			}
			catch (const std::exception &e) {
				std::cerr << "Error while handling a connection: " << e.what() << std::endl;
				handleFailure(slot);
			}
		}
		time_t now = SocketUtils::getCurrentTime();
		if (now == lastTimeoutCheck)
			continue;
		lastTimeoutCheck = now;
		try {
			checkTimeouts();
		}
		catch (const std::exception &e) {
			std::cerr << "Error while checking timeouts: " << e.what() << std::endl;
		}
	}
}

Client *WebServ::findClient(int clientFd, unsigned long clientId) {
	std::map<int, Client *>::iterator it = clients.find(clientFd);
	if (it == clients.end() || it->second->id != clientId)
		return (NULL);
	return (it->second);
}

// An exception while serving a connection answers 500 when nothing was sent yet;
// otherwise the connection is dropped. The server keeps running either way.
void WebServ::handleFailure(const Slot &slot) {
	if (slot.type == SLOT_LISTEN)
		return;
	Client *client = findClient(slot.clientFd, slot.clientId);
	if (!client)
		return;
	try {
		if (client->state != Client::SENDING && !client->hasPendingSend()) {
			stopCgi(*client);
			respondError(*client, 500);
			return;
		}
	}
	catch (const std::exception &) {
	}
	removeClient(client->fd);
}

void WebServ::handleEvent(const struct pollfd &pfd, const Slot &slot) {
	if (slot.type == SLOT_LISTEN) {
		if (pfd.revents & POLLIN)
			acceptNewConnection(pfd.fd);
		return;
	}
	Client *client = findClient(slot.clientFd, slot.clientId);
	if (!client)
		return;
	if (slot.type == SLOT_CLIENT) {
		if (pfd.revents & (POLLERR | POLLNVAL)) {
			removeClient(client->fd);
			return;
		}
		bool canWrite = (pfd.revents & POLLOUT) && client->hasPendingSend();
		bool canRead = (pfd.revents & POLLIN) != 0;
		if (canWrite && (client->state == Client::SENDING || !canRead))
			handleClientWrite(*client);
		else if (canRead)
			handleClientRead(*client);
		else if (pfd.revents & POLLHUP) {
			removeClient(client->fd);
			return;
		}
	}
	else if (slot.type == SLOT_CGI_PIPE && pfd.fd == client->cgiPipe)
		handleCgiRead(*client);
	else if (slot.type == SLOT_FILE_WRITE && pfd.fd == client->files.pendingFd())
		handleFileWrite(*client);
	else if (slot.type == SLOT_FILE_READ && pfd.fd == client->responseFd)
		handleFileRead(*client);
	client = findClient(slot.clientFd, slot.clientId);
	if (client)
		progress(*client);
}

void WebServ::acceptNewConnection(int serverFd) {
	struct sockaddr_in clientAddr;
	socklen_t clientLen = sizeof(clientAddr);
	int clientFd = accept(serverFd, reinterpret_cast<struct sockaddr *>(&clientAddr), &clientLen);
	if (clientFd < 0)
		return;
	try {
		SocketUtils::setNonBlocking(clientFd);
	}
	catch (const std::exception &) {
		close(clientFd);
		return;
	}
	int bufferSize = 1024 * 1024;
	setsockopt(clientFd, SOL_SOCKET, SO_RCVBUF, &bufferSize, sizeof(bufferSize));
	setsockopt(clientFd, SOL_SOCKET, SO_SNDBUF, &bufferSize, sizeof(bufferSize));
	uint32_t ip = ntohl(clientAddr.sin_addr.s_addr);
	std::ostringstream addr;
	addr << ((ip >> 24) & 255) << "." << ((ip >> 16) & 255) << "." << ((ip >> 8) & 255) << "." << (ip & 255);
	clients[clientFd] = new Client(clientFd, serverFd, ++nextClientId, addr.str());
}

void WebServ::handleClientRead(Client &client) {
	static char buffer[IO_BUFFER_SIZE];
	ssize_t bytesRead = recv(client.fd, buffer, sizeof(buffer), 0);
	if (bytesRead == 0 && client.state == Client::SENDING && !client.isDone()) {
		client.inputClosed = true;
		return;
	}
	if (bytesRead <= 0) {
		removeClient(client.fd);
		return;
	}
	if (client.state == Client::SENDING)
		return;
	client.lastActivity = SocketUtils::getCurrentTime();
	if (client.state == Client::READING_BODY)
		consumeBody(client, buffer, bytesRead);
	else if (client.state == Client::READING_HEADERS) {
		size_t searchFrom = client.headerBuffer.length() > 3 ? client.headerBuffer.length() - 3 : 0;
		client.headerBuffer.append(buffer, bytesRead);
		size_t headerEnd = client.headerBuffer.find("\r\n\r\n", searchFrom);
		if (headerEnd == std::string::npos) {
			if (client.headerBuffer.length() > Client::MAX_HEADER_SIZE)
				respondError(client, 431);
			return;
		}
		if (headerEnd > Client::MAX_HEADER_SIZE) {
			respondError(client, 431);
			return;
		}
		std::string rest = client.headerBuffer.substr(headerEnd + 4);
		client.headerBuffer.erase(headerEnd + 4);
		onHeadersComplete(client, rest.data(), rest.length());
	}
}

static std::string lowercase(const std::string &str) {
	std::string result = str;
	for (size_t i = 0; i < result.length(); ++i)
		result[i] = std::tolower(static_cast<unsigned char>(result[i]));
	return (result);
}

// Content-Length must be plain digits; Transfer-Encoding wins over it (RFC 9112).
void WebServ::onHeadersComplete(Client &client, const char *rest, size_t len) {
	client.request = new HttpRequest(client.headerBuffer);
	client.server = &getServerForRequest(client.request, client.serverFd);
	if (!client.request->isValid()) {
		respondError(client, client.request->getErrorCode());
		return;
	}
	const HttpRequest &req = *client.request;
	if (req.hasHeader("Transfer-Encoding")) {
		if (lowercase(req.getHeader("Transfer-Encoding")) != "chunked") {
			respondError(client, 501);
			return;
		}
		client.chunked = true;
	}
	else if (req.hasHeader("Content-Length")) {
		std::string value = req.getHeader("Content-Length");
		if (value.empty() || value.length() > 18 || value.find_first_not_of("0123456789") != std::string::npos) {
			respondError(client, 400);
			return;
		}
		std::istringstream(value) >> client.contentLength;
	}
	client.framingKnown = true;
	client.response = new HttpResponse();
	client.bodyAction = client.response->begin(req, *client.server, sessions, client.contentLength, client.files);
	if (client.bodyAction == HttpResponse::BODY_NONE) {
		respond(client);
		return;
	}
	bool hasBody = client.chunked || client.contentLength > 0;
	if (client.bodyAction == HttpResponse::BODY_CGI && hasBody) {
		client.reqTmpPath = Client::makeTempPath("req");
		int fd = open(client.reqTmpPath.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
		if (fd < 0) {
			client.reqTmpPath.clear();
			respondError(client, 500);
			return;
		}
		client.files.start(fd, client.reqTmpPath, false);
	}
	if (hasBody && lowercase(req.getHeader("Expect")) == "100-continue")
		client.queueResponse("HTTP/1.1 100 Continue\r\n\r\n");
	client.state = Client::READING_BODY;
	if (!hasBody)
		bodyComplete(client);
	else if (len > 0)
		consumeBody(client, rest, len);
}

void WebServ::consumeBody(Client &client, const char *data, size_t len) {
	std::string decoded;
	Client::BodyStatus status = client.decodeBody(data, len, decoded);
	if (status == Client::BODY_ERROR) {
		respondError(client, 400);
		return;
	}
	if (client.bodyReceived > client.response->getMaxBodySize()) {
		respondError(client, 413);
		return;
	}
	if (client.bodyAction == HttpResponse::BODY_CGI)
		client.files.append(decoded.data(), decoded.length());
	else if (client.bodyAction == HttpResponse::BODY_UPLOAD && !client.uploadFailed) {
		if (!client.response->feedUpload(decoded.data(), decoded.length()))
			client.uploadFailed = true;
	}
	else if (client.bodyAction == HttpResponse::BODY_MEMORY && client.bodyHead.length() < HttpResponse::MEMORY_BODY_LIMIT)
		client.bodyHead.append(decoded.substr(0, HttpResponse::MEMORY_BODY_LIMIT - client.bodyHead.length()));
	if (status == Client::BODY_DONE)
		bodyComplete(client);
}

// The body is fully received: closes the destination files once their data is written.
void WebServ::bodyComplete(Client &client) {
	if (client.bodyAction == HttpResponse::BODY_CGI)
		client.files.finish();
	else if (client.bodyAction == HttpResponse::BODY_UPLOAD)
		client.response->endUpload();
	client.state = Client::FLUSHING_BODY;
}

// Moves a connection forward when no I/O is needed: once the body is on disk the CGI is
// started or the response is finished; once the CGI exited and its output is on disk the
// response is built.
void WebServ::progress(Client &client) {
	if (client.state == Client::FLUSHING_BODY && client.files.idle()) {
		if (client.bodyAction == HttpResponse::BODY_CGI)
			startCgi(client);
		else {
			client.response->finish(*client.request, *client.server, sessions, client.bodyHead, client.bodyReceived);
			respond(client);
		}
		return;
	}
	if (client.state == Client::CGI_RUNNING && client.cgiPipeClosed) {
		if (!client.cgiExited) {
			int status;
			if (waitpid(client.cgiPid, &status, WNOHANG) == client.cgiPid) {
				client.cgiExited = true;
				client.cgiStatus = status;
				client.cgiPid = -1;
			}
		}
		if (client.cgiExited && client.files.idle())
			finishCgi(client);
	}
}

void WebServ::startCgi(Client &client) {
	HttpResponse &res = *client.response;
	const HttpRequest &req = *client.request;
	CgiContext ctx;
	ctx.scriptName = res.getCgiScriptName();
	ctx.pathInfo = res.getCgiPathInfo();
	ctx.serverName = client.server->getServerName();
	if (ctx.serverName.empty())
		ctx.serverName = req.getHeader("Host").substr(0, req.getHeader("Host").find(':'));
	std::ostringstream port;
	port << serverSockets[client.serverFd].port;
	ctx.serverPort = port.str();
	ctx.remoteAddr = client.remoteAddr;
	for (std::map<int, ListenAddress>::iterator it = serverSockets.begin(); it != serverSockets.end(); ++it)
		ctx.fdsToClose.push_back(it->first);
	for (std::map<int, Client *>::iterator it = clients.begin(); it != clients.end(); ++it)
		it->second->collectFds(ctx.fdsToClose);
	CgiProcess proc = CgiHandler::startCgi(res.getCgiExecPath(), res.getCgiScriptPath(), req,
		client.reqTmpPath, client.bodyReceived, ctx);
	if (!proc.valid) {
		respondError(client, 500);
		return;
	}
	client.cgiPid = proc.pid;
	client.cgiPipe = proc.pipeOut;
	client.cgiLastOutput = SocketUtils::getCurrentTime();
	client.state = Client::CGI_RUNNING;
}

// CGI output: the headers are kept in memory until the blank line; the body goes to a
// temporary file so a large output never lives in memory.
void WebServ::appendCgiOutput(Client &client, const char *data, size_t len) {
	if (!client.cgiHeadersDone) {
		client.cgiHeaderBuffer.append(data, len);
		size_t headerEnd;
		size_t bodyStart;
		if (!CgiHandler::findHeaderEnd(client.cgiHeaderBuffer, headerEnd, bodyStart)) {
			if (client.cgiHeaderBuffer.length() > Client::MAX_HEADER_SIZE * 4)
				throw std::runtime_error("CGI headers too large");
			return;
		}
		client.cgiHeadersDone = true;
		std::string body = client.cgiHeaderBuffer.substr(bodyStart);
		client.cgiHeaderBuffer.erase(headerEnd);
		appendCgiOutput(client, body.data(), body.length());
		return;
	}
	if (len == 0)
		return;
	if (client.cgiTmpPath.empty()) {
		client.cgiTmpPath = Client::makeTempPath("cgi");
		int fd = open(client.cgiTmpPath.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
		if (fd < 0) {
			client.cgiTmpPath.clear();
			throw std::runtime_error("cannot create CGI temporary file");
		}
		client.files.start(fd, client.cgiTmpPath, false);
	}
	client.files.append(data, len);
	client.cgiBodySize += len;
}

void WebServ::handleCgiRead(Client &client) {
	static char buffer[IO_BUFFER_SIZE];
	ssize_t bytesRead = read(client.cgiPipe, buffer, sizeof(buffer));
	if (bytesRead > 0) {
		client.cgiLastOutput = SocketUtils::getCurrentTime();
		appendCgiOutput(client, buffer, bytesRead);
		return;
	}
	close(client.cgiPipe);
	client.cgiPipe = -1;
	client.cgiPipeClosed = true;
	client.cgiReadError = (bytesRead < 0);
	if (!client.cgiTmpPath.empty())
		client.files.finish();
}

// 500 if the CGI crashed or exited with an error, 502 if its output has no header block.
void WebServ::finishCgi(Client &client) {
	int status = client.cgiStatus;
	bool crashed = WIFSIGNALED(status) || (WIFEXITED(status) && WEXITSTATUS(status) != 0);
	if (crashed || client.cgiReadError) {
		respondError(client, 500);
		return;
	}
	HttpResponse *res = new HttpResponse();
	delete client.response;
	client.response = res;
	if (!client.cgiHeadersDone || !CgiHandler::applyHeaders(client.cgiHeaderBuffer, *res)) {
		respondError(client, 502);
		return;
	}
	if (client.cgiBodySize > 0)
		res->setFileBody(client.cgiTmpPath, client.cgiBodySize);
	respond(client);
}

void WebServ::stopCgi(Client &client) {
	if (client.cgiPid > 0) {
		kill(client.cgiPid, SIGKILL);
		waitpid(client.cgiPid, NULL, 0);
		client.cgiPid = -1;
	}
	if (client.cgiPipe >= 0) {
		close(client.cgiPipe);
		client.cgiPipe = -1;
	}
}

// Queues the response held by client.response. A response sent before the whole request
// was read keeps reading (and discarding) after it, so closing never resets the connection.
void WebServ::respond(Client &client) {
	HttpResponse &res = *client.response;
	if (res.getIsFileResponse()) {
		client.responseFd = open(res.getFilePath().c_str(), O_RDONLY | O_CLOEXEC);
		if (client.responseFd < 0)
			res.setErrorResponse(500, client.server);
		else
			client.responseRemaining = res.getFileSize();
	}
	client.inputClosed = !client.requestPending();
	client.state = Client::SENDING;
	client.queueResponse(res.buildResponseString());
	client.responseReady = true;
}

void WebServ::respondError(Client &client, int code) {
	client.files.abort();
	if (client.responseFd >= 0) {
		close(client.responseFd);
		client.responseFd = -1;
		client.responseRemaining = 0;
	}
	if (!client.server)
		client.server = &getServerForRequest(NULL, client.serverFd);
	if (!client.response)
		client.response = new HttpResponse();
	client.response->setErrorResponse(code, client.server);
	respond(client);
}

void WebServ::handleClientWrite(Client &client) {
	ssize_t bytesSent = send(client.fd, client.sendBuffer.data() + client.sendOffset,
		client.sendBuffer.length() - client.sendOffset, 0);
	if (bytesSent <= 0) {
		removeClient(client.fd);
		return;
	}
	client.sendOffset += bytesSent;
	client.lastActivity = SocketUtils::getCurrentTime();
	if (client.isDone() && client.inputClosed)
		removeClient(client.fd);
}

void WebServ::handleFileRead(Client &client) {
	static char buffer[IO_BUFFER_SIZE];
	size_t toRead = client.responseRemaining < sizeof(buffer) ? client.responseRemaining : sizeof(buffer);
	ssize_t bytesRead = read(client.responseFd, buffer, toRead);
	if (bytesRead <= 0) {
		removeClient(client.fd);
		return;
	}
	client.queueResponse(std::string(buffer, bytesRead));
	client.responseRemaining -= bytesRead;
	if (client.responseRemaining == 0) {
		close(client.responseFd);
		client.responseFd = -1;
	}
}

void WebServ::handleFileWrite(Client &client) {
	if (client.files.writeSome())
		return;
	stopCgi(client);
	respondError(client, 500);
}

// Client timeout: an idle connection is closed, a partial request gets 408. A response
// that stops moving is dropped; after a response sent early the connection lingers for
// LINGER_TIMEOUT. A CGI silent for CGI_TIMEOUT (no output, or not exiting after closing its
// output) is killed and answered with 504.
void WebServ::checkTimeouts() {
	time_t now = SocketUtils::getCurrentTime();
	std::vector<int> toRemove;
	for (std::map<int, Client *>::iterator it = clients.begin(); it != clients.end(); ++it) {
		Client &c = *it->second;
		if (c.state == Client::CGI_RUNNING) {
			if (now - c.cgiLastOutput > Client::CGI_TIMEOUT) {
				stopCgi(c);
				respondError(c, 504);
			}
			continue;
		}
		if (c.state == Client::FLUSHING_BODY)
			continue;
		const ServerConfig &srv = c.server ? *c.server : getServerForRequest(NULL, c.serverFd);
		time_t idle = now - c.lastActivity;
		if (c.state == Client::SENDING && c.isDone()) {
			if (idle > LINGER_TIMEOUT)
				toRemove.push_back(c.fd);
		}
		else if (idle <= srv.getClientTimeout())
			continue;
		else if (c.state == Client::SENDING || c.timedOut
			|| (c.state == Client::READING_HEADERS && c.headerBuffer.empty()))
			toRemove.push_back(c.fd);
		else {
			c.timedOut = true;
			c.lastActivity = now;
			respondError(c, 408);
		}
	}
	for (size_t i = 0; i < toRemove.size(); ++i)
		removeClient(toRemove[i]);
}

void WebServ::removeClient(int clientFd) {
	std::map<int, Client *>::iterator it = clients.find(clientFd);
	if (it == clients.end())
		return;
	stopCgi(*it->second);
	delete it->second;
	clients.erase(it);
	close(clientFd);
}

// Among the servers listening on the socket's host:port, the one whose server_name matches
// the Host header (case-insensitive, port removed); otherwise the first one declared.
const ServerConfig &WebServ::getServerForRequest(const HttpRequest *req, int serverFd) {
	const ListenAddress &socketAddr = serverSockets[serverFd];
	std::string host = req ? lowercase(req->getHeader("Host")) : "";
	host = host.substr(0, host.find(':'));
	const std::vector<ServerConfig> &servers = config.getServers();
	const ServerConfig *defaultServer = NULL;
	for (size_t i = 0; i < servers.size(); ++i) {
		const std::vector<ListenAddress> &listens = servers[i].getListens();
		for (size_t j = 0; j < listens.size(); ++j) {
			if (listens[j].addr != socketAddr.addr || listens[j].port != socketAddr.port)
				continue;
			if (!defaultServer)
				defaultServer = &servers[i];
			if (!host.empty() && lowercase(servers[i].getServerName()) == host)
				return (servers[i]);
		}
	}
	return (defaultServer ? *defaultServer : servers[0]);
}
