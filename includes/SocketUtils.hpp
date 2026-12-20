#ifndef SOCKETUTILS_HPP
# define SOCKETUTILS_HPP

# include <sys/socket.h>
# include <netinet/in.h>
# include <fcntl.h>
# include <unistd.h>
# include <ctime>
# include <stdint.h>

class SocketUtils {
private:
	SocketUtils();
	SocketUtils(const SocketUtils &other);
	SocketUtils &operator=(const SocketUtils &other);
	~SocketUtils();

public:
	static int createListeningSocket(uint32_t addr, int port);
	static void setNonBlocking(int fd);
	static time_t getCurrentTime();
};

#endif
