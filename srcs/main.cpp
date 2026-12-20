#include "Config.hpp"
#include "WebServ.hpp"
#include <iostream>
#include <exception>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <cstring>
#include <sys/stat.h>

// Absolute working directory taken from PWD (getcwd is not allowed), trusted only if it
// is the same inode as "."; empty when it cannot be validated.
static std::string findWorkingDir(char **envp) {
	for (size_t i = 0; envp && envp[i]; ++i) {
		if (std::strncmp(envp[i], "PWD=", 4) != 0 || envp[i][4] != '/')
			continue;
		struct stat pwdStat;
		struct stat dotStat;
		if (stat(envp[i] + 4, &pwdStat) == 0 && stat(".", &dotStat) == 0
			&& pwdStat.st_dev == dotStat.st_dev && pwdStat.st_ino == dotStat.st_ino) {
			std::string dir = envp[i] + 4;
			while (dir.length() > 1 && dir[dir.length() - 1] == '/')
				dir.erase(dir.length() - 1);
			return (dir);
		}
		return ("");
	}
	return ("");
}

int main(int argc, char **argv, char **envp) {
	signal(SIGINT, WebServ::signalHandler);
	signal(SIGTERM, WebServ::signalHandler);
	signal(SIGPIPE, SIG_IGN);
	std::srand(static_cast<unsigned int>(std::time(NULL)));
	if (argc > 2) {
		std::cerr << "Usage: " << argv[0] << " [config_file]" << std::endl;
		return (1);
	}
	const char *configPath = (argc == 2) ? argv[1] : "webserv.conf";
	try {
		Config config;
		config.load(configPath, findWorkingDir(envp));
		WebServ webserv(config);
		webserv.setupServers();
		std::cout << "WebServ is running..." << std::endl;
		webserv.run();
	}
	catch(const std::exception &e) {
		std::cerr << "Fatal Error: " << e.what() << std::endl;
		return (1);
	}
	return (0);
}
