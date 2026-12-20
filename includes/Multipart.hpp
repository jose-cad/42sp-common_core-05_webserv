#ifndef MULTIPART_HPP
# define MULTIPART_HPP

# include <string>

// Receives the parts found by MultipartParser. Returning false aborts the parsing.
class MultipartSink {
public:
	virtual ~MultipartSink() {}
	virtual bool beginPart(const std::string &fileName) = 0;
	virtual bool partData(const char *data, size_t len) = 0;
	virtual bool endPart() = 0;
};

// Incremental multipart/form-data parser: the body can be fed in blocks of any size.
class MultipartParser {
public:
	MultipartParser(const std::string &boundary, MultipartSink &sink);
	~MultipartParser();

	bool feed(const char *data, size_t len);
	bool isFinished() const;

	static std::string extractBoundary(const std::string &contentType);

private:
	enum State { PREAMBLE, AFTER_DELIMITER, HEADERS, BODY, DONE, FAILED };

	std::string delimiter;
	MultipartSink &sink;
	std::string buffer;
	State state;

	bool step();
	static std::string extractFileName(const std::string &headers);

	MultipartParser(const MultipartParser &other);
	MultipartParser &operator=(const MultipartParser &other);
};

#endif
