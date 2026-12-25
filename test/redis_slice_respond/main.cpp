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

// a server which answers one request with a value of the given length
static void serve(int fd, const std::string& value)
{
	char buf[1024];
	if (read(fd, buf, sizeof(buf)) <= 0) {
		_exit(1);
	}
	snprintf(buf, sizeof(buf), "$%d\r\n", (int) value.size());
	std::string out = buf + value + "\r\n";
	size_t off = 0;
	while (off < out.size()) {
		ssize_t n = write(fd, out.c_str() + off, out.size() - off);
		if (n <= 0) {
			break;
		}
		off += n;
	}
	_exit(0);
}

static std::string value_of(int len)
{
	std::string value;
	for (int i = 0; i < len; i++) {
		value += (char) ('a' + i % 26);
	}
	return value;
}

static void test(int len)
{
	const std::string value = value_of(len);

	acl::server_socket server;
	if (!server.open("127.0.0.1:0")) {
		printf("listen error %s\n", acl::last_serror());
		exit(1);
	}

	if (fork() == 0) {
		acl::socket_stream* conn = server.accept();
		if (conn == NULL) {
			_exit(1);
		}
		serve(conn->sock_handle(), value);
	}

	acl::redis_client client(server.get_addr(), 5, 5);
	client.set_slice_respond(true);

	acl::redis cmd(&client);
	acl::string dummy;
	cmd.get("key", dummy);

	const acl::redis_result* result = cmd.get_result();
	CHECK(result != NULL);
	acl::string got;
	if (result) {
		result->argv_to_string(got);
	}
	if (value != std::string(got.c_str(), got.size())) {
		printf("length %d: got %d\n", len, (int) got.size());
		failed++;
	}
}

int main(void)
{
	acl::acl_cpp_init();

	const int lens[] = { 1, 8190, 8191, 8192, 8193, 16382, 16383, 16384, 100000 };
	for (size_t i = 0; i < sizeof(lens) / sizeof(lens[0]); i++) {
		test(lens[i]);
	}

	printf("%s\n", failed == 0 ? "all ok" : "FAILED");
	return failed == 0 ? 0 : 1;
}
