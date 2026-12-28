// Optional per-node deployment settings, separate from the legacy access
// file.
struct Deployment {
	string endpoint, remote, key, group_dir;
	Names services, review;
	Strings handlers, reviewers, probes;
	long long count = 0, days = 0;

	int mode(const string& id) const
	{
		return handlers.count(id) ? 2 : services.count(id);
	}
	bool rule(const string& type, const string& x,
		std::istringstream& row, bool& retention)
	{
		string y, z, extra;
		if (type == "groups") {
			if (!group_dir.empty() || x[0] != '/' || x.size() < 2)
				return false;
			group_dir = x;
		} else if (type == "health") {
			Probe probe;
			string spec;
			std::getline(row, spec);
			if (!name_ok(x) || !probe.parse(spec) ||
				!probes.emplace(x, spec).second)
				return false;
		} else if (type == "keep") {
			if (retention || !(row >> y) ||
				!Parameters::integer(x, 0, 10000, count) ||
				!Parameters::integer(y, 0, 36500, days))
				return false;
			retention = true;
		} else if (type == "approve") {
			if (!name_ok(x) || !review.insert(x).second)
				return false;
			if ((row >> y) && (!valid_set(y) || y == "*"))
				return false;
			if (!y.empty())
				reviewers[x] = y;
		} else if (type == "publish") {
			if (!name_ok(x) || handlers.count(x) ||
				!services.insert(x).second)
				return false;
		} else if (type == "apply") {
			if (!(row >> y) || !name_ok(x) || y[0] != '/' ||
				services.count(x) ||
				!handlers.emplace(x, y).second)
				return false;
		} else if (type == "peer") {
			if (!endpoint.empty() || !(row >> y >> z) ||
				!name_ok(y) || z.size() != 64 ||
				z.find_first_not_of("0123456789abcdef") !=
				string::npos ||
				(x[0] != '/' && !loopback(x)))
				return false;
			endpoint = x;
			remote = y;
			key = z;
		} else
			return false;
		return !(row >> extra);
	}
	bool load_policy(const string& node)
	{
		string path = filename() + ".deploy";
		struct stat st;
		if (lstat(path.c_str(), &st))
			return errno == ENOENT;
		Document file;
		if (!file.read_file(path))
			return false;
		std::istringstream lines(file.text);
		string line;
		bool retention = false;
		while (std::getline(lines, line)) {
			std::istringstream row(line);
			string type, host, x;
			if (!(row >> type) || type[0] == '#')
				continue;
			if (!(row >> host >> x) || !name_ok(host))
				return false;
			if (host != node)
				continue;
			if (!rule(type, x, row, retention))
				return false;
		}
		return true;
	}
};

// Rebuild an allowlisted configuration request, never proxy raw browser
// headers.
int proxy(const Deployment& policy, const Call& c, json_node& input,
	acl::string& body)
{
	acl::json wire;
	wire.get_root()
		.add_text("cmd", c.cmd.c_str())
		.add_text("node", policy.remote.c_str());
	if (c.cmd == "config_publish" && version_id(c.reason))
		wire.get_root().add_text("release_ref", c.reason.c_str());
	for (const char* k : {"id", "content", "revision", "version"})
		if (input[k])
			wire.get_root().add_text(k, field(input, k).c_str());
	acl::http_request http(policy.endpoint.c_str(), 3, 55);
	http.request_header()
		.set_url("/api")
		.set_keep_alive(false)
		.set_content_type("application/json");
	http.request_header().add_entry("X-Master-Web-Peer", "1");
	http.request_header().add_entry(
		"Authorization", ("Bearer " + policy.key).c_str());
	string data = wire.get_root().to_string().c_str();
	if (!http.request(data.data(), data.size()) || !http.get_body(body))
		return 502;
	acl::json result;
	result.update(body.c_str());
	int status = http.http_status();
	if (!result.finish() ||
		atoi(field(result.get_root(), "status").c_str()) != status ||
		status == 401 || status < 200 || status > 599 ||
		result.get_root()["token"])
		return 502;
	return status;
}

struct Backup {
	string id, user, action;
	long long seconds, nanos;
	bool operator<(const Backup& b) const
	{
		if (seconds != b.seconds)
			return seconds > b.seconds;
		if (nanos != b.nanos)
			return nanos > b.nanos;
		return id > b.id;
	}
};

bool history(const Deployment& policy, const string& dir, const string& path,
	std::vector<Backup>& items, const string& protect = "")
{
	DIR* dp = opendir(dir.c_str());
	if (!dp)
		return false;
	while (struct dirent* entry = readdir(dp)) {
		Backup b;
		b.id = entry->d_name;
		Document doc;
		if (!version(dir, b.id, path, doc, b.user, b.action))
			continue;
#ifdef __APPLE__
		b.nanos = doc.st.st_mtimespec.tv_nsec;
#else
		b.nanos = doc.st.st_mtim.tv_nsec;
#endif
		b.seconds = doc.st.st_mtime;
		items.push_back(b);
	}
	closedir(dp);
	std::sort(items.begin(), items.end());
	long long cutoff = time(NULL) - policy.days * 86400;
	size_t kept = 0;
	for (const auto& b : items) {
		bool expired = (policy.days && b.seconds < cutoff) ||
			(policy.count && kept >= (size_t)policy.count);
		if (expired && b.id != protect) {
			if (unlink((dir + "/" + b.id).c_str()) &&
				errno != ENOENT)
				return false;
		} else
			items[kept++] = b;
	}
	items.resize(kept);
	return true;
}

struct Service {
	Names pids;
	int prefork = 0;
	void read_children(json_node* children)
	{
		for (json_node* p = children->first_child(); p;
			p = children->next_child()) {
			string pid = field(*p, "pid");
			if (!pid.empty())
				pids.insert(pid);
		}
	}
	bool read(const string& addr, const string& path)
	{
		acl::json list;
		if (!fetch(addr, "list", list))
			return false;
		json_node* items = rows(list);
		for (json_node* v = items->first_child(); v;
			v = items->next_child()) {
			if (field(*v, "conf") != path)
				continue;
			prefork = atoi(field(*v, "proc_prefork").c_str());
			json_node* children = (*v)["procs"]
				? (*v)["procs"]->get_obj()
				: NULL;
			if (!children)
				return true;
			read_children(children);
			return true;
		}
		return false;
	}
};

bool restart_and_check(const string& addr, const string& path,
	const Names& old, int expected)
{
	Call restart;
	restart.cmd = "restart";
	restart.path = path;
	acl::string reply;
	if (forward(addr, "restart", restart.body(Account()), reply) != 200)
		return false;
	acl::json json;
	json.update(reply.c_str());
	if (!json.finish() || field(json.get_root(), "status") != "200")
		return false;
	Names stable;
	int healthy = 0;
	for (int i = 0; i < 20; i++) {
		acl::fiber::delay(250);
		Service now;
		if (!now.read(addr, path))
			return false;
		bool ready = now.prefork == expected &&
			now.pids.size() >= (size_t)expected;
		for (const string& pid : now.pids)
			if (old.count(pid))
				ready = false;
		if (!ready || now.pids != stable)
			healthy = 0;
		stable = now.pids;
		if (ready && ++healthy >= 5)
			return true;
	}
	return false;
}

// Optional, operator-installed local check for configuration types that
// require site-specific activation. No shell, browser arguments, or inherited
// credentials.
bool trusted_handler(const string& path)
{
#if defined(__linux__) && defined(__GLIBC__) && defined(__GLIBC_PREREQ)
#if __GLIBC_PREREQ(2, 34)
	struct stat st;
	if (path.size() >= PATH_MAX ||
		(path.size() >= 3 && path.substr(path.size() - 3) == ".cf"))
		return false;
	if (path.empty() || path[0] != '/' ||
		path.find("/../") != string::npos ||
		lstat(path.c_str(), &st) || !S_ISREG(st.st_mode) ||
		st.st_nlink != 1 ||
		(st.st_uid != 0 && st.st_uid != geteuid()) ||
		(st.st_mode & 0022) || access(path.c_str(), X_OK))
		return false;
	return true;
#endif
#endif
	(void)path;
	return false;
}

bool run_handler(const string& handler, bool rollback)
{
#if defined(__linux__) && defined(__GLIBC__) && defined(__GLIBC_PREREQ)
#if __GLIBC_PREREQ(2, 34)
	if (!trusted_handler(handler))
		return false;
	posix_spawn_file_actions_t files;
	posix_spawnattr_t attr;
	if (posix_spawn_file_actions_init(&files))
		return false;
	if (posix_spawnattr_init(&attr)) {
		posix_spawn_file_actions_destroy(&files);
		return false;
	}
	char executable[PATH_MAX], restore[] = "rollback",
				apply[] = "publish",
				env[] = "PATH=/usr/bin:/bin";
	snprintf(executable, sizeof(executable), "%s", handler.c_str());
	char* argv[] = {executable, rollback ? restore : apply, NULL};
	char* environment[] = {env, NULL};
	pid_t pid = -1;
	bool ok = !posix_spawn_file_actions_addopen(
			  &files, 0, "/dev/null", O_RDONLY, 0) &&
		!posix_spawn_file_actions_addopen(
			&files, 1, "/dev/null", O_WRONLY, 0) &&
		!posix_spawn_file_actions_adddup2(&files, 1, 2) &&
		!posix_spawn_file_actions_addclosefrom_np(&files, 3) &&
		!posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP) &&
		!posix_spawnattr_setpgroup(&attr, 0) &&
		!posix_spawn(&pid, handler.c_str(), &files, &attr, argv,
			environment);
	posix_spawnattr_destroy(&attr);
	posix_spawn_file_actions_destroy(&files);
	if (!ok)
		return false;
	int status = 0;
	for (int i = 0; i < 100; i++) {
		pid_t done = waitpid(pid, &status, WNOHANG);
		if (done == pid)
			return WIFEXITED(status) && WEXITSTATUS(status) == 0;
		if (done < 0 && errno != EINTR)
			return false;
		acl::fiber::delay(100);
	}
	kill(-pid, SIGKILL);
	while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
	}
#endif
#endif
	(void)handler;
	(void)rollback;
	return false;
}

// 424 signals failed deployment with verified recovery. 503 requires operator
// action.
int activate(const string& addr, const Document& doc, const string& text,
	const Service& before, int expected, const string& handler,
	string& message)
{
	Document installed;
	if (!installed.read_file(doc.path, false) || installed.text != text) {
		message = "写入后文件发生变化，已停止发布，请人工检查";
		return 503;
	}
	if (!handler.empty()) {
		if (run_handler(handler, false)) {
			message = "已发布，节点检查通过";
			return 200;
		}
		if (replace_file(installed, doc.text) != 200) {
			message = "发布检查未通过，"
				"文件已变化或恢复失败，请立即核查";
			return 503;
		}
		if (!run_handler(handler, true)) {
			message = "已恢复原文件，"
				"但节点恢复检查失败，请人工核查";
			return 503;
		}
		message = "发布检查失败，已自动恢复原文件"
			"并通过节点恢复检查";
		return 424;
	}
	if (restart_and_check(addr, doc.path, before.pids, expected)) {
		message = "发布成功，新 worker 已通过稳定性检查";
		return 200;
	}
	Service failed;
	bool known = failed.read(addr, doc.path);
	if (replace_file(installed, doc.text) != 200) {
		message = "发布失败，原文件未能恢复，"
			"请立即检查磁盘和备份";
		return 503;
	}
	if (!known ||
		!restart_and_check(
			addr, doc.path, failed.pids, before.prefork)) {
		message = "已恢复原文件，"
			"但无法确认原服务健康，请人工检查";
		return 503;
	}
	message = "发布失败，已自动恢复原文件"
		"并验证原服务重新运行";
	return 424;
}
