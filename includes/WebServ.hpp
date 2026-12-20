#ifndef WEBSERV_HPP
# define WEBSERV_HPP

# include "Config.hpp"
# include "Client.hpp"
# include "HttpResponse.hpp"
# include <vector>
# include <map>
# include <csignal>
# include <poll.h>

class HttpRequest;

class WebServ {
public:
	WebServ(Config &config);
	~WebServ();

	static volatile sig_atomic_t isRunning;
	static void signalHandler(int signum);

	void setupServers();
	void run();

private:
	enum SlotType { SLOT_LISTEN, SLOT_CLIENT, SLOT_CGI_PIPE, SLOT_FILE_WRITE, SLOT_FILE_READ };
	struct Slot {
		SlotType type;
		int clientFd;
		unsigned long clientId;
	};

	static const size_t IO_BUFFER_SIZE = 262144;
	static const time_t LINGER_TIMEOUT = 2;

	Config &config;
	std::map<int, ListenAddress> serverSockets;
	std::map<int, Client *> clients;
	SessionMap sessions;
	unsigned long nextClientId;

	void buildPollSet(std::vector<struct pollfd> &pollfds, std::vector<Slot> &slots, std::vector<int> &waitingCgi);
	void addSlot(std::vector<struct pollfd> &pollfds, std::vector<Slot> &slots, int fd, short events, SlotType type, const Client *client);
	Client *findClient(int clientFd, unsigned long clientId);
	void handleEvent(const struct pollfd &pfd, const Slot &slot);
	void handleFailure(const Slot &slot);
	void acceptNewConnection(int serverFd);
	void handleClientRead(Client &client);
	void handleClientWrite(Client &client);
	void handleCgiRead(Client &client);
	void handleFileWrite(Client &client);
	void handleFileRead(Client &client);
	void onHeadersComplete(Client &client, const char *rest, size_t len);
	void consumeBody(Client &client, const char *data, size_t len);
	void bodyComplete(Client &client);
	void appendCgiOutput(Client &client, const char *data, size_t len);
	void progress(Client &client);
	void startCgi(Client &client);
	void finishCgi(Client &client);
	void stopCgi(Client &client);
	void respond(Client &client);
	void respondError(Client &client, int code);
	void checkTimeouts();
	void removeClient(int clientFd);
	const ServerConfig &getServerForRequest(const HttpRequest *req, int serverFd);

	WebServ(const WebServ &other);
	WebServ &operator=(const WebServ &other);
};

#endif
