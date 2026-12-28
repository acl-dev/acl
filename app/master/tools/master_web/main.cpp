#include "stdafx.h"
#include "master_service.h"
#include "http_service.h"
#include "console.h"
#include <web_assets.h>

static bool asset(HttpResponse& res, const char* type, const char* data)
{
	res.setContentType(type);
	res.setContentLength(strlen(data));
	return res.write(data, strlen(data));
}

int main(int argc, char** argv)
{
	acl::acl_cpp_init();
	if (argc > 1 && !strcmp(argv[1], "init")) {
		if (argc != 3 && argc != 4) {
			fprintf(stderr,
				"usage: master_web init ACCESS_FILE "
				"[MASTER_SOCKET_OR_HOST:PORT]\n");
			return 1;
		}
		const char* endpoint =
			"/opt/soft/acl-master/var/public/master.sock";
		return create_access(argv[2], argc == 4 ? argv[3] : endpoint);
	}
	master_service ms;
	ms.set_cfg_int(var_conf_int_tab)
		.set_cfg_int64(var_conf_int64_tab)
		.set_cfg_str(var_conf_str_tab)
		.set_cfg_bool(var_conf_bool_tab);
	ms.get_service()
		.Get("/",
			[](HttpRequest&, HttpResponse& r) {
				return asset(
				r, "text/html; charset=utf-8", html);
			})
		.Get("/logo.svg",
			[](HttpRequest&, HttpResponse& r) {
				return asset(r, "image/svg+xml", logo);
			})
		.Get("/style.css",
			[](HttpRequest&, HttpResponse& r) {
				return asset(
				r, "text/css; charset=utf-8", css);
			})
		.Get("/en.js",
			[](HttpRequest&, HttpResponse& r) {
				return asset(r,
				"text/javascript; charset=utf-8", en_js);
			})
		.Get("/app.js",
			[](HttpRequest&, HttpResponse& r) {
				return asset(r,
				"text/javascript; charset=utf-8", js);
			})
		.Get("/health",
			[](HttpRequest&, HttpResponse& r) {
				return asset(r, "text/plain", "ok\n");
			})
		.Post("/api", console_api)
		.Default([](const char*, HttpRequest&, HttpResponse& r) {
			r.setStatus(404);
			asset(r, "text/plain", "Not found\n");
			return false;
		});
	if (argc == 1 || !strcasecmp(argv[1], "alone")) {
		// The ACL fiber runtime otherwise treats redirected stdin as
		// daemon mode.
		setenv("MASTER_SERVICE", "ALONE", 1);
		acl::log::stdout_open(true);
		acl::master_log_enable(false);
		const char* addr = argc >= 4 ? argv[3] : "127.0.0.1|8088";
		ms.run_alone(addr, argc >= 3 ? argv[2] : NULL);
	} else {
		ms.run_daemon(argc, argv);
	}
	return 0;
}
