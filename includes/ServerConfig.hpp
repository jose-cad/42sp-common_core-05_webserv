#ifndef SERVERCONFIG_HPP
# define SERVERCONFIG_HPP

# include "LocationConfig.hpp"
# include <string>
# include <vector>
# include <map>
# include <stdint.h>

struct ListenAddress {
	std::string host;
	int port;
	uint32_t addr;
};

class ServerConfig {
public:
	ServerConfig();
	ServerConfig(const ServerConfig &other);
	ServerConfig &operator=(const ServerConfig &other);
	~ServerConfig();

	const std::vector<ListenAddress> &getListens() const;
	const std::string &getServerName() const;
	const std::map<int, std::string> &getErrorPages() const;
	size_t getClientMaxBodySize() const;
	const std::string &getRoot() const;
	const std::string &getIndex() const;
	const std::vector<LocationConfig> &getLocations() const;
	int getClientTimeout() const;
	const LocationConfig *findLocation(const std::string &path) const;
	const std::string *getErrorPageContent(int code) const;
	void setErrorPageContent(int code, const std::string &content);

	void addListen(const ListenAddress &address);
	void setServerName(const std::string &name);
	void addErrorPage(int code, const std::string &path);
	void setClientMaxBodySize(size_t size);
	void setRoot(const std::string &rootDir);
	void setIndex(const std::string &indexFile);
	void addLocation(const LocationConfig &location);
	void setClientTimeout(int seconds);

private:
	std::vector<ListenAddress> listens;
	std::string serverName;
	std::map<int, std::string> errorPages;
	std::map<int, std::string> errorPageContent;
	size_t clientMaxBodySize;
	std::string root;
	std::string index;
	std::vector<LocationConfig> locations;
	int clientTimeout;
};

#endif
