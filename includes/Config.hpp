#ifndef CONFIG_HPP
# define CONFIG_HPP

# include "ServerConfig.hpp"
# include <string>
# include <vector>
# include <set>
# include <fstream>
# include <stdexcept>

class Config {
public:
	Config();
	~Config();

	void load(const std::string &filename, const std::string &cwd);
	const std::vector<ServerConfig> &getServers() const;

private:
	std::vector<ServerConfig> servers;
	std::string cwd;
	int lineNumber;

	bool nextLine(std::ifstream &file, std::vector<std::string> &tokens, bool &hasSemicolon);
	void parseServerBlock(std::ifstream &file, ServerConfig &server);
	void parseLocationBlock(std::ifstream &file, LocationConfig &location);
	void validateServer(ServerConfig &server, int startLine);
	void validateAll();
	void checkDuplicate(std::set<std::string> &seen, const std::string &directive);
	std::string absolutePath(const std::string &path) const;
	ListenAddress parseListen(const std::string &value);
	std::runtime_error error(const std::string &reason) const;
	static size_t parseBodySize(const std::string &value);
	static int parseErrorCode(const std::string &value);
	static bool parsePositiveInt(const std::string &value, int &result);

	Config(const Config &other);
	Config &operator=(const Config &other);
};

#endif
