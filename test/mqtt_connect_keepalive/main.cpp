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

static acl::mqtt_message* read_message(const std::string& data)
{
	peer from(data);
	acl::mqtt_client client(from.conn());
	return client.get_message();
}

int main(void)
{
	acl::acl_cpp_init();

	// CONNECT with the keep alive 0x0102 and the client id "ab"
	acl::mqtt_message* msg = read_message(std::string(
		"\x10\x0e\x00\x04MQTT\x04\x02\x01\x02\x00\x02" "ab", 16));
	acl::mqtt_connect* connect = dynamic_cast<acl::mqtt_connect*>(msg);
	CHECK(connect != NULL);
	CHECK(connect && connect->get_keep_alive() == 0x0102);
	delete msg;

	printf("%s\n", failed == 0 ? "all ok" : "FAILED");
	return failed == 0 ? 0 : 1;
}
