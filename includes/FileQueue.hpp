#ifndef FILEQUEUE_HPP
# define FILEQUEUE_HPP

# include <string>
# include <deque>
# include <vector>

// Data waiting to be written to regular files. Writes happen one at a time, only when
// poll() reports the front file as writable; files are written in the order they were
// started and closed once finished and flushed.
class FileQueue {
public:
	static const size_t BUFFER_LIMIT = 1024 * 1024;

	FileQueue();
	~FileQueue();

	void start(int fd, const std::string &path, bool removeOnAbort);
	void append(const char *data, size_t len);
	void finish();
	int pendingFd() const;
	bool writeSome();
	bool idle() const;
	bool full() const;
	void abort();
	void collectFds(std::vector<int> &fds) const;

private:
	struct Job {
		int fd;
		std::string path;
		std::string data;
		bool finished;
		bool removeOnAbort;
	};

	std::deque<Job> jobs;
	size_t buffered;

	void settle();

	FileQueue(const FileQueue &other);
	FileQueue &operator=(const FileQueue &other);
};

#endif
