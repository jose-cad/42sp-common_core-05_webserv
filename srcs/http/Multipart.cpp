#include "Multipart.hpp"
#include <cctype>

static const size_t MAX_PART_HEADERS = 16384;

// The body starts with "--boundary" and every later delimiter is "\r\n--boundary": the
// buffer is primed with "\r\n" so a single delimiter string matches both.
MultipartParser::MultipartParser(const std::string &boundary, MultipartSink &s) :
	delimiter("\r\n--" + boundary),
	sink(s),
	buffer("\r\n"),
	state(PREAMBLE)
	{}

MultipartParser::~MultipartParser() {}

bool MultipartParser::isFinished() const {
	return (state == DONE);
}

static std::string toLower(const std::string &str) {
	std::string result = str;
	for (size_t i = 0; i < result.length(); ++i)
		result[i] = std::tolower(static_cast<unsigned char>(result[i]));
	return (result);
}

// Takes the boundary parameter of a Content-Type header, with or without quotes.
std::string MultipartParser::extractBoundary(const std::string &contentType) {
	std::string lower = toLower(contentType);
	if (lower.compare(0, 19, "multipart/form-data") != 0)
		return ("");
	size_t pos = lower.find("boundary=");
	if (pos == std::string::npos)
		return ("");
	std::string value = contentType.substr(pos + 9);
	if (!value.empty() && value[0] == '"') {
		size_t close = value.find('"', 1);
		if (close == std::string::npos)
			return ("");
		return (value.substr(1, close - 1));
	}
	size_t end = value.find_first_of("; \t");
	if (end != std::string::npos)
		value.erase(end);
	if (value.length() > 70)
		return ("");
	return (value);
}

// filename="..." (or an unquoted token) from the Content-Disposition header; "" if absent.
std::string MultipartParser::extractFileName(const std::string &headers) {
	std::string lower = toLower(headers);
	size_t disposition = lower.find("content-disposition:");
	if (disposition == std::string::npos)
		return ("");
	size_t lineEnd = lower.find("\r\n", disposition);
	size_t pos = lower.find("filename=", disposition);
	if (pos == std::string::npos || (lineEnd != std::string::npos && pos > lineEnd))
		return ("");
	pos += 9;
	if (pos < headers.length() && headers[pos] == '"') {
		size_t close = headers.find('"', pos + 1);
		if (close == std::string::npos)
			return ("");
		return (headers.substr(pos + 1, close - pos - 1));
	}
	size_t end = headers.find_first_of("; \t\r", pos);
	if (end == std::string::npos)
		end = headers.length();
	return (headers.substr(pos, end - pos));
}

bool MultipartParser::feed(const char *data, size_t len) {
	if (state == DONE || state == FAILED)
		return (state == DONE);
	buffer.append(data, len);
	while (step())
		;
	return (state != FAILED);
}

// Consumes as much of the buffer as the current state allows; returns true while progress
// is possible. In PREAMBLE and BODY the last delimiter.length() - 1 bytes are kept, since
// they may be the beginning of a delimiter split across two blocks.
bool MultipartParser::step() {
	if (state == PREAMBLE || state == BODY) {
		size_t pos = buffer.find(delimiter);
		if (pos == std::string::npos) {
			size_t keep = delimiter.length() - 1;
			if (buffer.length() > keep) {
				size_t emit = buffer.length() - keep;
				if (state == BODY && !sink.partData(buffer.data(), emit)) {
					state = FAILED;
					return (false);
				}
				buffer.erase(0, emit);
			}
			return (false);
		}
		if (state == BODY && ((pos > 0 && !sink.partData(buffer.data(), pos)) || !sink.endPart())) {
			state = FAILED;
			return (false);
		}
		buffer.erase(0, pos + delimiter.length());
		state = AFTER_DELIMITER;
		return (true);
	}
	if (state == AFTER_DELIMITER) {
		if (buffer.length() < 2)
			return (false);
		if (buffer.compare(0, 2, "--") == 0) {
			state = DONE;
			buffer.clear();
			return (false);
		}
		if (buffer.compare(0, 2, "\r\n") != 0) {
			state = FAILED;
			return (false);
		}
		buffer.erase(0, 2);
		state = HEADERS;
		return (true);
	}
	if (state == HEADERS) {
		std::string headers;
		size_t consumed;
		if (buffer.compare(0, 2, "\r\n") == 0)
			consumed = 2;
		else {
			size_t end = buffer.find("\r\n\r\n");
			if (end == std::string::npos) {
				if (buffer.length() > MAX_PART_HEADERS)
					state = FAILED;
				return (false);
			}
			headers = buffer.substr(0, end + 2);
			consumed = end + 4;
		}
		buffer.erase(0, consumed);
		if (!sink.beginPart(extractFileName(headers))) {
			state = FAILED;
			return (false);
		}
		state = BODY;
		return (true);
	}
	if (state == DONE)
		buffer.clear();
	return (false);
}
