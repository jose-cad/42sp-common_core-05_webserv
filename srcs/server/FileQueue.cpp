#include "FileQueue.hpp"
#include <cstdio>
#include <unistd.h>

FileQueue::FileQueue() : buffered(0) {}

FileQueue::~FileQueue() {
	abort();
}

void FileQueue::start(int fd, const std::string &path, bool removeOnAbort) {
	Job job;
	job.fd = fd;
	job.path = path;
	job.finished = false;
	job.removeOnAbort = removeOnAbort;
	jobs.push_back(job);
}

void FileQueue::append(const char *data, size_t len) {
	if (jobs.empty() || len == 0)
		return;
	jobs.back().data.append(data, len);
	buffered += len;
}

void FileQueue::finish() {
	if (!jobs.empty())
		jobs.back().finished = true;
	settle();
}

// Closes the finished jobs at the front whose data is already on disk.
void FileQueue::settle() {
	while (!jobs.empty() && jobs.front().finished && jobs.front().data.empty()) {
		close(jobs.front().fd);
		jobs.pop_front();
	}
}

int FileQueue::pendingFd() const {
	if (jobs.empty() || jobs.front().data.empty())
		return (-1);
	return (jobs.front().fd);
}

bool FileQueue::writeSome() {
	if (jobs.empty() || jobs.front().data.empty())
		return (true);
	Job &job = jobs.front();
	ssize_t written = write(job.fd, job.data.data(), job.data.length());
	if (written <= 0)
		return (false);
	job.data.erase(0, written);
	buffered -= written;
	settle();
	return (true);
}

bool FileQueue::idle() const {
	return (buffered == 0 && (jobs.empty() || !jobs.front().finished));
}

bool FileQueue::full() const {
	return (buffered >= BUFFER_LIMIT);
}

void FileQueue::abort() {
	while (!jobs.empty()) {
		close(jobs.front().fd);
		if (jobs.front().removeOnAbort)
			std::remove(jobs.front().path.c_str());
		jobs.pop_front();
	}
	buffered = 0;
}

void FileQueue::collectFds(std::vector<int> &fds) const {
	for (size_t i = 0; i < jobs.size(); ++i)
		fds.push_back(jobs[i].fd);
}
