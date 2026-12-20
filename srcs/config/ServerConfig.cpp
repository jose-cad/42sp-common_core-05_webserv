#include "ServerConfig.hpp"

ServerConfig::ServerConfig() :
	serverName(""),
	clientMaxBodySize(1048576),
	root(""), index(""),
	clientTimeout(60)
	{}

ServerConfig::ServerConfig(const ServerConfig &other) {
	*this = other;
}

ServerConfig &ServerConfig::operator=(const ServerConfig &other) {
	if (this != &other) {
		listens = other.listens;
		serverName = other.serverName;
		errorPages = other.errorPages;
		errorPageContent = other.errorPageContent;
		clientMaxBodySize = other.clientMaxBodySize;
		root = other.root;
		index = other.index;
		locations = other.locations;
		clientTimeout = other.clientTimeout;
	}
	return (*this);
}

ServerConfig::~ServerConfig() {}

const std::vector<ListenAddress> &ServerConfig::getListens() const {
	return (listens);
}

int ServerConfig::getClientTimeout() const {
	return (clientTimeout);
}

// Longest location prefix that matches path on a segment boundary; NULL if none.
const LocationConfig *ServerConfig::findLocation(const std::string &path) const {
	std::string searchUri = path;
	if (searchUri.length() > 1 && searchUri[searchUri.length() - 1] == '/')
		searchUri.erase(searchUri.length() - 1);
	const LocationConfig *matched = NULL;
	size_t longestMatch = 0;
	for (size_t i = 0; i < locations.size(); ++i) {
		std::string locPath = locations[i].getPath();
		if (locPath.length() > 1 && locPath[locPath.length() - 1] == '/')
			locPath.erase(locPath.length() - 1);
		if (searchUri.compare(0, locPath.length(), locPath) != 0)
			continue;
		if (searchUri.length() == locPath.length() || searchUri[locPath.length()] == '/' || locPath == "/") {
			if (matched == NULL || locPath.length() > longestMatch) {
				longestMatch = locPath.length();
				matched = &locations[i];
			}
		}
	}
	return (matched);
}

const std::string &ServerConfig::getServerName() const {
	return (serverName);
}

const std::map<int, std::string> &ServerConfig::getErrorPages() const {
	return (errorPages);
}

size_t ServerConfig::getClientMaxBodySize() const {
	return (clientMaxBodySize);
}

const std::string &ServerConfig::getRoot() const {
	return (root);
}

const std::string &ServerConfig::getIndex() const {
	return (index);
}

const std::vector<LocationConfig> &ServerConfig::getLocations() const {
	return (locations);
}

void ServerConfig::addListen(const ListenAddress &address) {
	listens.push_back(address);
}

void ServerConfig::setClientTimeout(int seconds) {
	clientTimeout = seconds;
}

void ServerConfig::setServerName(const std::string &name) {
	serverName = name;
}

const std::string *ServerConfig::getErrorPageContent(int code) const {
	std::map<int, std::string>::const_iterator it = errorPageContent.find(code);
	if (it == errorPageContent.end())
		return (NULL);
	return (&it->second);
}

void ServerConfig::setErrorPageContent(int code, const std::string &content) {
	errorPageContent[code] = content;
}

void ServerConfig::addErrorPage(int code, const std::string &path) {
	errorPages[code] = path;
}

void ServerConfig::setClientMaxBodySize(size_t size) {
	clientMaxBodySize = size;
}

void ServerConfig::setRoot(const std::string &rootDir) {
	root = rootDir;
}

void ServerConfig::setIndex(const std::string &indexFile) {
	index = indexFile;
}

void ServerConfig::addLocation(const LocationConfig &location) {
	locations.push_back(location);
}
