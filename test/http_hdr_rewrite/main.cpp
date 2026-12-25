#include <stdio.h>
#include <string.h>
#include <string>
#include "lib_acl.h"
#include "http/lib_http.h"
#include "http/lib_http_util.h"

static int failed = 0;

#define CHECK(cond) do { \
	if (!(cond)) { \
		printf("line %d failed: %s\n", __LINE__, #cond); \
		failed++; \
	} \
} while (0)

static const char* value(const HTTP_HDR_REQ* req, const char* name)
{
	const char* ptr = http_hdr_entry_value(&req->hdr, name);
	return ptr ? ptr : "";
}

int main(void)
{
	acl_lib_init();

	HTTP_HDR_REQ* req = http_hdr_req_create("http://a.test/old?x=1", "GET",
			"HTTP/1.1");
	CHECK(req != NULL);

	HTTP_HDR_REQ* other = http_hdr_req_rewrite(req, "http://b.test/new?y=2");
	CHECK(other != NULL);
	CHECK(strcmp(value(other, "GET"), "/new?y=2 HTTP/1.1") == 0);
	CHECK(strcmp(value(other, "Host"), "b.test") == 0);
	CHECK(strcmp(http_hdr_req_url_path(other), "/new") == 0);
	http_hdr_req_free(other);

	// a relative one keeps the host
	other = http_hdr_req_rewrite(req, "/rel");
	CHECK(other != NULL);
	CHECK(strcmp(value(other, "GET"), "/rel HTTP/1.1") == 0);
	CHECK(strcmp(value(other, "Host"), "a.test") == 0);
	http_hdr_req_free(other);

	http_hdr_req_free(req);

	// adds to the existing entry
	HTTP_UTIL* util = http_util_req_new("http://a.test/", "GET");
	http_util_set_req_cookie(util, "Cookie", "a=1");
	http_util_set_req_cookie(util, "Cookie", "b=2");
	CHECK(strncmp(value(util->hdr_req, "Cookie"), "a=1; ", 5) == 0);
	CHECK(strstr(value(util->hdr_req, "Cookie"), "b=2") != NULL);
	http_util_free(util);

	printf("%s\n", failed == 0 ? "all ok" : "FAILED");
	return failed == 0 ? 0 : 1;
}
