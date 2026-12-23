#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <string>
#include "acl_cpp/lib_acl.hpp"

static int failed = 0;

#define CHECK(cond) do { \
	if (!(cond)) { \
		printf("line %d failed: %s\n", __LINE__, #cond); \
		failed++; \
	} \
} while (0)

// A connection from which the given data can be read, followed by its end.
class peer
{
public:
	peer(const std::string& data)
	{
		int fds[2];
		if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == -1) {
			perror("socketpair");
			exit(1);
		}
		if (write(fds[1], data.c_str(), data.size())
			!= (ssize_t) data.size()) {
			perror("write");
			exit(1);
		}
		close(fds[1]);

		conn_.open(fds[0]);
		conn_.set_rw_timeout(5);
	}

	acl::socket_stream& conn(void) { return conn_; }

private:
	acl::socket_stream conn_;
};

static const char* responses =
	"HTTP/1.1 304 Not Modified\r\n"
	"Content-Length: 20\r\n"
	"Content-Encoding: gzip\r\n"
	"ETag: \"x\"\r\n"
	"\r\n"
	"HTTP/1.1 200 OK\r\n"
	"Content-Length: 2\r\n"
	"\r\n"
	"ok";

int main(void)
{
	acl::acl_cpp_init();

	{
		peer from(responses);
		acl::http_client http(&from.conn(), true);
		CHECK(http.read_head());
		CHECK(http.response_status() == 304);
		acl::string body;
		CHECK(http.read_body(body) == 0);
		CHECK(body.empty());

		CHECK(http.read_head());
		CHECK(http.response_status() == 200);
		CHECK(http.read_body(body) == 2);
		CHECK(body == "ok");
	}

	{
		peer from(responses);
		acl::http_client http(&from.conn(), true);
		char buf[64];
		CHECK(http.read_head());
		CHECK(http.read_body(buf, sizeof(buf)) == 0);
		CHECK(http.read_head());
		CHECK(http.response_status() == 200);
		CHECK(http.read_body(buf, sizeof(buf)) == 2);
	}

	printf("%s\n", failed == 0 ? "all ok" : "FAILED");
	return failed == 0 ? 0 : 1;
}
