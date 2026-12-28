#include "stdafx.h"
#include "master_service.h"
#include "http_service.h"
#include "console.h"
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

extern char* web_root;
static std::string default_root;

// Resolve before daemon startup changes the working directory.
static std::string asset_directory(const char* program)
{
#ifdef __APPLE__
	char path[PATH_MAX];
	uint32_t size = sizeof(path);
	if (_NSGetExecutablePath(path, &size) == 0)
		program = path;
#elif defined(__linux__)
	program = "/proc/self/exe";
#endif
	char resolved[PATH_MAX];
	if (!realpath(program, resolved))
		return "";
	std::string dir(resolved);
	dir.erase(dir.rfind('/'));
	if (dir.size() >= 5 && dir.substr(dir.size() - 5) == "/sbin")
		return dir.substr(0, dir.size() - 5) + "/conf/web";
	return dir + "/web";
}

// Only fixed route names reach this function. Do not follow file symlinks.
static bool read_asset(const char* name, std::string& data)
{
	std::string root = web_root && *web_root ? web_root : default_root;
	if (root.empty() || root[0] != '/')
		return false;
	int dir = open(root.c_str(), O_DIRECTORY | O_RDONLY | O_CLOEXEC);
	if (dir < 0)
		return false;
	int fd = openat(dir, name,
		O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
	close(dir);
	if (fd < 0)
		return false;
	struct stat st;
	bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode)
		&& st.st_size > 0 && st.st_size <= 8 * 1024 * 1024;
	if (ok)
		data.resize((size_t) st.st_size);
	size_t pos = 0;
	while (pos < data.size()) {
		ssize_t n = read(fd, &data[pos], data.size() - pos);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			break;
		pos += (size_t) n;
	}
	close(fd);
	return ok && pos == data.size();
}

static bool plain(HttpResponse& res, const char* text)
{
	res.setContentType("text/plain");
	res.setContentLength(strlen(text));
	return res.write(text, strlen(text));
}

static http_handler_t asset(const char* name, const char* type)
{
	return [name, type](HttpRequest&, HttpResponse& res) {
		std::string data;
		if (!read_asset(name, data)) {
			res.setStatus(404);
			return plain(res, "Not found\n");
		}
		res.setContentType(type);
		res.setContentLength(data.size());
		return res.write(data.data(), data.size());
	};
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
	default_root = asset_directory(argv[0]);
	master_service ms;
	ms.set_cfg_int(var_conf_int_tab)
		.set_cfg_int64(var_conf_int64_tab)
		.set_cfg_str(var_conf_str_tab)
		.set_cfg_bool(var_conf_bool_tab);
	const char* js = "text/javascript; charset=utf-8";
	auto index = asset("index.html", "text/html; charset=utf-8");
	ms.get_service()
		.Get("/", index)
		.Get("/index.html", index)
		.Get("/logo.svg", asset("logo.svg", "image/svg+xml"))
		.Get("/style.css",
			asset("style.css", "text/css; charset=utf-8"))
		.Get("/en.js", asset("en.js", js))
		.Get("/markdown-it.min.js", asset("markdown-it.min.js", js))
		.Get("/help.js", asset("help.js", js))
		.Get("/app.js", asset("app.js", js))
		.Get("/health",
			[](HttpRequest&, HttpResponse& r) {
				return plain(r, "ok\n");
			})
		.Post("/api", console_api)
		.Default([](const char*, HttpRequest&, HttpResponse& r) {
			r.setStatus(404);
			plain(r, "Not found\n");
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
