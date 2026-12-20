#include "Config.hpp"
#include <fstream>
#include <sstream>
#include <iostream>
#include <stdexcept>
#include <cctype>
#include <cstring>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>

Config::Config() : lineNumber(0) {}

Config::~Config() {}

std::runtime_error Config::error(const std::string &reason) const {
	std::ostringstream msg;
	msg << "Config error at line " << lineNumber << ": " << reason;
	return (std::runtime_error(msg.str()));
}

// Reads the next non-empty line and splits it into tokens. A trailing ';' is removed and
// reported through hasSemicolon; a ';' anywhere else is an error.
bool Config::nextLine(std::ifstream &file, std::vector<std::string> &tokens, bool &hasSemicolon) {
	std::string line;
	while (std::getline(file, line)) {
		++lineNumber;
		size_t hash = line.find('#');
		if (hash != std::string::npos)
			line.erase(hash);
		size_t last = line.find_last_not_of(" \t\r");
		if (last == std::string::npos)
			continue;
		line.erase(last + 1);
		hasSemicolon = (line[line.length() - 1] == ';');
		if (hasSemicolon)
			line.erase(line.length() - 1);
		if (line.find(';') != std::string::npos)
			throw error("unexpected ';'");
		tokens.clear();
		std::istringstream stream(line);
		std::string token;
		while (stream >> token)
			tokens.push_back(token);
		if (tokens.empty())
			throw error("empty directive");
		return (true);
	}
	return (false);
}

void Config::load(const std::string &filename, const std::string &workingDir) {
	cwd = workingDir;
	lineNumber = 0;
	std::ifstream file(filename.c_str());
	if (!file.is_open())
		throw std::runtime_error("Could not open config file: " + filename);
	std::vector<std::string> tokens;
	bool hasSemicolon;
	while (nextLine(file, tokens, hasSemicolon)) {
		if (hasSemicolon || tokens.size() != 2 || tokens[0] != "server" || tokens[1] != "{")
			throw error("expected 'server {'");
		int startLine = lineNumber;
		ServerConfig server;
		parseServerBlock(file, server);
		validateServer(server, startLine);
		servers.push_back(server);
	}
	validateAll();
}

void Config::checkDuplicate(std::set<std::string> &seen, const std::string &directive) {
	if (!seen.insert(directive).second)
		throw error("duplicate directive '" + directive + "'");
}

std::string Config::absolutePath(const std::string &path) const {
	if (path.empty() || path[0] == '/' || cwd.empty())
		return (path);
	if (path == ".")
		return (cwd);
	if (path.compare(0, 2, "./") == 0)
		return (cwd + path.substr(1));
	return (cwd + "/" + path);
}

static bool isDirectory(const std::string &path) {
	struct stat st;
	return (stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode));
}

static bool isHttpMethod(const std::string &method) {
	return (method == "GET" || method == "POST" || method == "DELETE");
}

void Config::parseServerBlock(std::ifstream &file, ServerConfig &server) {
	std::vector<std::string> tokens;
	bool hasSemicolon;
	std::set<std::string> seen;
	std::set<std::string> locationPaths;
	while (nextLine(file, tokens, hasSemicolon)) {
		const std::string &name = tokens[0];
		if (name == "}" && tokens.size() == 1 && !hasSemicolon)
			return;
		if (name == "location") {
			if (hasSemicolon || tokens.size() != 3 || tokens[2] != "{")
				throw error("expected 'location <path> {'");
			if (tokens[1][0] != '/')
				throw error("location path must start with '/'");
			if (!locationPaths.insert(tokens[1]).second)
				throw error("duplicate location '" + tokens[1] + "'");
			LocationConfig location(tokens[1]);
			parseLocationBlock(file, location);
			server.addLocation(location);
			continue;
		}
		if (!hasSemicolon)
			throw error("missing ';' after '" + name + "'");
		size_t argc = tokens.size() - 1;
		if (name == "listen" && argc == 1) {
			ListenAddress address = parseListen(tokens[1]);
			const std::vector<ListenAddress> &listens = server.getListens();
			for (size_t i = 0; i < listens.size(); ++i) {
				if (listens[i].addr == address.addr && listens[i].port == address.port)
					throw error("duplicate listen '" + tokens[1] + "'");
			}
			server.addListen(address);
		}
		else if (name == "server_name" && argc == 1) {
			checkDuplicate(seen, name);
			server.setServerName(tokens[1]);
		}
		else if (name == "root" && argc == 1) {
			checkDuplicate(seen, name);
			server.setRoot(absolutePath(tokens[1]));
		}
		else if (name == "index" && argc == 1) {
			checkDuplicate(seen, name);
			server.setIndex(tokens[1]);
		}
		else if (name == "client_max_body_size" && argc == 1) {
			checkDuplicate(seen, name);
			try {
				server.setClientMaxBodySize(parseBodySize(tokens[1]));
			}
			catch (const std::exception &e) {
				throw error(e.what());
			}
		}
		else if (name == "client_timeout" && argc == 1) {
			checkDuplicate(seen, name);
			int seconds;
			if (!parsePositiveInt(tokens[1], seconds))
				throw error("client_timeout must be a positive integer");
			server.setClientTimeout(seconds);
		}
		else if (name == "error_page" && argc >= 2) {
			for (size_t i = 1; i < tokens.size() - 1; ++i) {
				try {
					server.addErrorPage(parseErrorCode(tokens[i]), tokens.back());
				}
				catch (const std::exception &e) {
					throw error(e.what());
				}
			}
		}
		else
			throw error("unknown directive or wrong number of arguments: '" + name + "'");
	}
	throw error("server block not closed");
}

void Config::parseLocationBlock(std::ifstream &file, LocationConfig &location) {
	std::vector<std::string> tokens;
	bool hasSemicolon;
	std::set<std::string> seen;
	while (nextLine(file, tokens, hasSemicolon)) {
		const std::string &name = tokens[0];
		if (name == "}" && tokens.size() == 1 && !hasSemicolon) {
			if (location.getCgiExtension().empty() != location.getCgiPath().empty())
				throw error("cgi_ext and cgi_path must be used together");
			if (!location.getCgiExtension().empty())
				location.addCgi(location.getCgiExtension(), location.getCgiPath());
			return;
		}
		if (!hasSemicolon)
			throw error("missing ';' after '" + name + "'");
		size_t argc = tokens.size() - 1;
		if (name == "root" && argc == 1) {
			checkDuplicate(seen, name);
			location.setRoot(absolutePath(tokens[1]));
		}
		else if (name == "index" && argc == 1) {
			checkDuplicate(seen, name);
			location.setIndex(tokens[1]);
		}
		else if (name == "autoindex" && argc == 1) {
			checkDuplicate(seen, name);
			if (tokens[1] != "on" && tokens[1] != "off")
				throw error("autoindex must be 'on' or 'off'");
			location.setAutoindex(tokens[1] == "on");
		}
		else if ((name == "allow_methods" || name == "cgi_methods") && argc >= 1) {
			checkDuplicate(seen, name);
			for (size_t i = 1; i < tokens.size(); ++i) {
				if (!isHttpMethod(tokens[i]))
					throw error("unsupported method '" + tokens[i] + "'");
				if (name == "allow_methods")
					location.addAllowedMethod(tokens[i]);
				else
					location.addCgiMethod(tokens[i]);
			}
		}
		else if ((name == "cgi_ext" || name == "cgi_path") && argc == 1) {
			checkDuplicate(seen, name);
			if (name == "cgi_ext")
				location.setCgiExtension(tokens[1]);
			else {
				if (tokens[1].find('/') == std::string::npos)
					throw error("cgi_path must be a path (absolute or with '/')");
				location.setCgiPath(absolutePath(tokens[1]));
			}
		}
		else if (name == "cgi" && argc == 2) {
			if (tokens[1].length() < 2 || tokens[1][0] != '.')
				throw error("cgi extension must start with '.'");
			if (tokens[2].find('/') == std::string::npos)
				throw error("cgi interpreter must be a path (absolute or with '/')");
			location.addCgi(tokens[1], absolutePath(tokens[2]));
		}
		else if (name == "client_max_body_size" && argc == 1) {
			checkDuplicate(seen, name);
			try {
				location.setClientMaxBodySize(parseBodySize(tokens[1]));
			}
			catch (const std::exception &e) {
				throw error(e.what());
			}
		}
		else if (name == "upload_store" && argc == 1) {
			checkDuplicate(seen, name);
			std::string store = absolutePath(tokens[1]);
			if (!isDirectory(store))
				throw error("upload_store '" + tokens[1] + "' is not a directory");
			location.setUploadStore(store);
		}
		else if (name == "return" && argc == 2) {
			checkDuplicate(seen, name);
			int code;
			if (!parsePositiveInt(tokens[1], code)
				|| (code != 301 && code != 302 && code != 303 && code != 307 && code != 308))
				throw error("return code must be 301, 302, 303, 307 or 308");
			location.setRedirectCode(code);
			location.setRedirectUrl(tokens[2]);
		}
		else
			throw error("unknown directive or wrong number of arguments: '" + name + "'");
	}
	throw error("location block not closed");
}

// Accepts "port" or "host:port"; the host is resolved with getaddrinfo (IPv4 only).
ListenAddress Config::parseListen(const std::string &value) {
	ListenAddress address;
	std::string portStr = value;
	address.host = "0.0.0.0";
	size_t colon = value.rfind(':');
	if (colon != std::string::npos) {
		address.host = value.substr(0, colon);
		portStr = value.substr(colon + 1);
		if (address.host.empty())
			throw error("invalid listen '" + value + "'");
	}
	if (!parsePositiveInt(portStr, address.port) || address.port > 65535)
		throw error("invalid port in listen '" + value + "'");
	struct addrinfo hints;
	std::memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE;
	struct addrinfo *result = NULL;
	int status = getaddrinfo(address.host.c_str(), NULL, &hints, &result);
	if (status != 0)
		throw error("cannot resolve host '" + address.host + "': " + gai_strerror(status));
	address.addr = reinterpret_cast<struct sockaddr_in *>(result->ai_addr)->sin_addr.s_addr;
	freeaddrinfo(result);
	return (address);
}

// Also loads the error pages into memory, so serving them never touches a file.
void Config::validateServer(ServerConfig &server, int startLine) {
	int savedLine = lineNumber;
	lineNumber = startLine;
	if (server.getListens().empty())
		throw error("server without 'listen'");
	const std::map<int, std::string> &pages = server.getErrorPages();
	for (std::map<int, std::string>::const_iterator it = pages.begin(); it != pages.end(); ++it) {
		std::string path = server.getRoot() + (it->second[0] == '/' ? "" : "/") + it->second;
		std::ifstream page(path.c_str(), std::ios::in | std::ios::binary);
		if (server.getRoot().empty() || !page.is_open())
			throw error("cannot read error_page '" + it->second + "'");
		std::ostringstream content;
		content << page.rdbuf();
		server.setErrorPageContent(it->first, content.str());
	}
	const std::vector<LocationConfig> &locations = server.getLocations();
	for (size_t i = 0; i < locations.size(); ++i) {
		std::string root = locations[i].getRoot().empty() ? server.getRoot() : locations[i].getRoot();
		if (root.empty() && locations[i].getRedirectCode() == 0)
			throw error("no 'root' for location '" + locations[i].getPath() + "'");
		if (!cwd.empty())
			continue;
		const std::map<std::string, std::string> &cgi = locations[i].getCgiHandlers();
		for (std::map<std::string, std::string>::const_iterator it = cgi.begin(); it != cgi.end(); ++it) {
			if (!root.empty() && root[0] == '/' && it->second[0] != '/')
				throw error("relative CGI interpreter with absolute root needs a valid PWD");
		}
	}
	lineNumber = savedLine;
}

static std::string listenKey(const ListenAddress &address) {
	std::ostringstream key;
	key << address.host << ":" << address.port;
	return (key.str());
}

// Same host:port with the same server_name is a duplicate; a wildcard and a specific
// address on the same port would make the second bind fail.
void Config::validateAll() {
	if (servers.empty())
		throw std::runtime_error("Config error: no 'server' block");
	for (size_t i = 0; i < servers.size(); ++i) {
		const std::vector<ListenAddress> &a = servers[i].getListens();
		for (size_t j = i; j < servers.size(); ++j) {
			const std::vector<ListenAddress> &b = servers[j].getListens();
			for (size_t x = 0; x < a.size(); ++x) {
				for (size_t y = 0; y < b.size(); ++y) {
					if (a[x].port != b[y].port || (i == j && x == y))
						continue;
					if (a[x].addr != b[y].addr && (a[x].addr == htonl(INADDR_ANY) || b[y].addr == htonl(INADDR_ANY)))
						throw std::runtime_error("Config error: " + listenKey(a[x]) + " conflicts with " + listenKey(b[y]));
					if (i != j && a[x].addr == b[y].addr && servers[i].getServerName() == servers[j].getServerName())
						throw std::runtime_error("Config error: duplicate server for " + listenKey(a[x])
							+ " (server_name '" + servers[i].getServerName() + "')");
				}
			}
		}
	}
}

bool Config::parsePositiveInt(const std::string &value, int &result) {
	if (value.empty() || value.length() > 9 || value.find_first_not_of("0123456789") != std::string::npos)
		return (false);
	std::istringstream iss(value);
	iss >> result;
	return (result > 0);
}

size_t Config::parseBodySize(const std::string &value) {
	if (value.empty()) {
		throw std::runtime_error("Invalid body size: empty value");
	}
	size_t i = 0;
	if (value[i] == '-') {
		throw std::runtime_error("Invalid body size: negative values not allowed");
	}
	while (i < value.length() && std::isdigit(value[i])) {
		i++;
	}
	if (i == 0) {
		throw std::runtime_error("Invalid body size: no digits found");
	}
	std::string numStr = value.substr(0, i);
	std::string suffix = value.substr(i);
	if (suffix.length() > 1) {
		throw std::runtime_error("Invalid body size: invalid suffix");
	}
	std::istringstream issNum(numStr);
	unsigned long num;
	if (!(issNum >> num))
		throw std::runtime_error("Invalid body size: not a valid number");
	if (suffix.empty()) {
		return (static_cast<size_t>(num));
	}
	char suffixChar = suffix[0];
	size_t multiplier = 1;
	switch (suffixChar) {
		case 'k':
		case 'K':
			multiplier = 1024;
			break;
		case 'm':
		case 'M':
			multiplier = 1024 * 1024;
			break;
		case 'g':
		case 'G':
			multiplier = 1024 * 1024 * 1024;
			break;
		case 't':
		case 'T':
			multiplier = static_cast<size_t>(1024UL * 1024 * 1024 * 1024);
			break;
		default:
			throw std::runtime_error("Invalid body size: unknown suffix '" + std::string(1, suffixChar) + "'");
	}
	return (static_cast<size_t>(num) * multiplier);
}

int Config::parseErrorCode(const std::string &value) {
	if (value.empty()) {
		throw std::runtime_error("Invalid error code: empty value");
	}
	std::istringstream iss(value);
	int code;
	char extra;
	if (!(iss >> code) || iss.get(extra)) {
		throw std::runtime_error("Invalid error code: '" + value + "' is not a valid number");
	}
	if (code < 100 || code > 599) {
		throw std::runtime_error("Invalid error code: " + value + " out of range (100-599)");
	}
	return (code);
}

const std::vector<ServerConfig> &Config::getServers() const {
	return (servers);
}
