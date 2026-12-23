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

int main(void)
{
	acl::acl_cpp_init();

	peer from(
		"GET /p?a=b=c&token=dG9rZW4=&x=1&x=2&empty=&none&=v HTTP/1.1\r\n"
		"Host: localhost\r\n\r\n");
	acl::http_client http(&from.conn());
	CHECK(http.read_head());

	const char* value = http.request_param("a");
	CHECK(value && strcmp(value, "b=c") == 0);
	value = http.request_param("token");
	CHECK(value && strcmp(value, "dG9rZW4=") == 0);
	value = http.request_param("x");
	CHECK(value && strcmp(value, "1") == 0);
	CHECK(http.request_param("empty") == NULL);
	CHECK(http.request_param("none") == NULL);

	printf("%s\n", failed == 0 ? "all ok" : "FAILED");
	return failed == 0 ? 0 : 1;
}
