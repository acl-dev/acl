// libFuzzer target for the static MIME transfer decoders in lib_acl_cpp.
// The first input byte picks the decoder; the rest is the input.
#include <stddef.h>
#include <stdint.h>
#include "acl_cpp/stdlib/string.hpp"
#include "acl_cpp/mime/mime_base64.hpp"
#include "acl_cpp/mime/mime_quoted_printable.hpp"
#include "acl_cpp/mime/mime_uucode.hpp"
#include "acl_cpp/mime/mime_xxcode.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
	if (size < 2 || size > (1 << 16)) {
		return 0;
	}
	const char* in = reinterpret_cast<const char*>(data + 1);
	int n = static_cast<int>(size - 1);
	acl::string out;
	switch (data[0] % 4) {
	case 0:
		acl::mime_base64::decode(in, n, &out);
		break;
	case 1:
		acl::mime_quoted_printable::decode(in, n, &out);
		break;
	case 2:
		acl::mime_uucode::decode(in, n, &out);
		break;
	default:
		acl::mime_xxcode::decode(in, n, &out);
		break;
	}
	return 0;
}
