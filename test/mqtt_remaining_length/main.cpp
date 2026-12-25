#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <string.h>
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

// to_string() is protected in the message classes and public in the base
static std::string build(acl::mqtt_message& msg)
{
	acl::string out;
	CHECK(msg.to_string(out));
	return std::string(out.c_str(), out.size());
}

int main(void)
{
	acl::acl_cpp_init();

	acl::mqtt_subscribe sub;
	sub.set_pkt_id(1).add_topic("a", acl::MQTT_QOS1);
	std::string want("\x82\x06\x00\x01\x00\x01" "a\x01", 8);
	CHECK(build(sub) == want);
	CHECK(build(sub) == want);

	acl::mqtt_unsubscribe unsub;
	unsub.set_pkt_id(1).add_topic("a");
	want = std::string("\xa2\x05\x00\x01\x00\x01" "a", 7);
	CHECK(build(unsub) == want);
	CHECK(build(unsub) == want);

	acl::mqtt_suback ack;
	ack.set_pkt_id(1).add_topic_qos(acl::MQTT_QOS1);
	want = std::string("\x90\x03\x00\x01\x01", 5);
	CHECK(build(ack) == want);
	CHECK(build(ack) == want);

	// a received message with two topics can be forwarded
	want = std::string("\xa2\x08\x00\x01\x00\x01" "a\x00\x01" "b", 10);
	peer from(want);
	acl::mqtt_client client(from.conn());
	acl::mqtt_message* msg = client.get_message();
	acl::mqtt_unsubscribe* got = dynamic_cast<acl::mqtt_unsubscribe*>(msg);
	CHECK(got && got->get_topics().size() == 2);
	CHECK(got && got->get_topics().size() == 2 && got->get_topics()[1] == "b");
	CHECK(msg && build(*msg) == want);
	delete msg;

	printf("%s\n", failed == 0 ? "all ok" : "FAILED");
	return failed == 0 ? 0 : 1;
}
