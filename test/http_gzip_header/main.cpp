#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <string>
#include <zlib.h>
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

static std::string gzip(const std::string& in, bool with_fields)
{
	z_stream zs;
	memset(&zs, 0, sizeof(zs));
	deflateInit2(&zs, 6, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY);

	gz_header head;
	memset(&head, 0, sizeof(head));
	if (with_fields) {
		head.name      = (Bytef*) "data.txt";
		head.comment   = (Bytef*) "a comment";
		head.extra     = (Bytef*) "ab\x02\0xy";
		head.extra_len = 6;
		head.hcrc      = 1;
		deflateSetHeader(&zs, &head);
	}

	std::string out(in.size() + 1024, 0);
	zs.next_in   = (Bytef*) in.data();
	zs.avail_in  = (uInt) in.size();
	zs.next_out  = (Bytef*) &out[0];
	zs.avail_out = (uInt) out.size();
	deflate(&zs, Z_FINISH);
	out.resize(zs.total_out);
	deflateEnd(&zs);
	return out;
}

static std::string response(const std::string& body, size_t chunk)
{
	std::string out = "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\n";
	char buf[64];

	if (chunk == 0) {
		snprintf(buf, sizeof(buf), "Content-Length: %d\r\n\r\n",
			(int) body.size());
		return out + buf + body;
	}

	out += "Transfer-Encoding: chunked\r\n\r\n";
	for (size_t i = 0; i < body.size(); i += chunk) {
		std::string part = body.substr(i, chunk);
		snprintf(buf, sizeof(buf), "%x\r\n", (unsigned) part.size());
		out += buf + part + "\r\n";
	}
	return out + "0\r\n\r\n";
}

int main(void)
{
	acl::acl_cpp_init();

	std::string text;
	for (int i = 0; i < 500; i++) {
		char buf[32];
		snprintf(buf, sizeof(buf), "line %d\n", i * i);
		text += buf;
	}

	const size_t chunks[] = { 0, 1, 7, 300 };
	for (int fields = 0; fields < 2; fields++) {
		for (size_t i = 0; i < sizeof(chunks) / sizeof(chunks[0]); i++) {
			// two responses, to see that the first is read exactly
			std::string data = response(gzip(text, fields == 1), chunks[i]);
			peer from(data + data);
			acl::http_client http(&from.conn(), true);
			for (int j = 0; j < 2; j++) {
				CHECK(http.read_head());
				acl::string body;
				while (http.read_body(body, false) > 0) {}
				CHECK(text == body.c_str());
				CHECK(!http.disconnected());
			}
		}
	}

	printf("%s\n", failed == 0 ? "all ok" : "FAILED");
	return failed == 0 ? 0 : 1;
}
