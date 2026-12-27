// libFuzzer target for the DNS reply parser in lib_acl (acl_rfc1035).
// Feeds raw bytes as a DNS response message and frees whatever it parses.
#include <stddef.h>
#include <stdint.h>
#include "net/acl_rfc1035.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
	if (size > (1 << 16)) {
		return 0;
	}
	ACL_RFC1035_MESSAGE* msg = acl_rfc1035_response_unpack(
		reinterpret_cast<const char*>(data), size);
	if (msg) {
		acl_rfc1035_message_destroy(msg);
	}
	return 0;
}
