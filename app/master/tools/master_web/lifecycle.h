// Separate coordinator policy. Missing file preserves unlimited retention.
struct Lifecycle {
	long long count = 0, days = 0;
	string endpoint, url;
	bool setting(const string& key, const string& x, const string& y)
	{
		if (key == "keep") {
			if (!admin::Parameters::integer(x, 0, 10000, count) ||
				!admin::Parameters::integer(
				y, 0, 36500, days))
				return false;
		} else if (key == "notify") {
			if (!admin::loopback(x) || y[0] != '/')
				return false;
			endpoint = x;
			url = y;
		} else
			return false;
		return true;
	}
	bool read()
	{
		string path = filename() + ".rollout";
		struct stat st;
		if (lstat(path.c_str(), &st))
			return errno == ENOENT;
		admin::Document file;
		if (!file.read_file(path))
			return false;
		std::istringstream lines(file.text);
		string line;
		Names seen;
		while (std::getline(lines, line)) {
			std::istringstream row(line);
			string key, x, y, extra;
			if (!(row >> key) || key[0] == '#')
				continue;
			if (!(row >> x >> y) || (row >> extra) ||
				!seen.insert(key).second)
				return false;
			if (!setting(key, x, y))
				return false;
		}
		return true;
	}
};

string queue_dir()
{
	return admin::releases_dir() + "/notifications";
}

void notify(const Plan& p)
{
	Lifecycle config;
	if (!config.read()) {
		logger_error("invalid rollout policy");
		return;
	}
	if (config.endpoint.empty())
		return;
	string event = admin::random_key().substr(0, 32);
	struct timespec stamp;
	clock_gettime(CLOCK_REALTIME, &stamp);
	string order =
		std::to_string(stamp.tv_sec * 1000000000LL + stamp.tv_nsec);
	string kind = p.state == "pending" ? "approval_requested"
		: p.state == "rejected"	   ? "rejected"
		: p.state == "ready"
		? (p.reviewer.empty() ? "created" : "approved")
		: "release_result";
	acl::json doc;
	json_node& targets = doc.create_array();
	for (const auto& it : p.items)
		targets.add_child(
			doc.create_node()
				.add_text("node", it.node.c_str())
				.add_text("id", it.id.c_str())
				.add_text("state", it.state.c_str()));
	doc.get_root()
		.add_text("event", kind.c_str())
		.add_text("event_id", event.c_str())
		.add_text("release_id", p.id.c_str())
		.add_text("state", p.state.c_str())
		.add_number("updated", p.updated)
		.add_text("author", p.author.c_str())
		.add_text("reviewer", p.reviewer.c_str())
		.add_text("executor", p.executor.c_str())
		.add_child("targets", targets);
	if (event.empty() || !admin::private_folder(queue_dir()) ||
		!admin::durable(queue_dir() + "/" + order + "-" + event,
			doc.get_root().to_string().c_str()))
		logger_error("notification queue write failed for %s",
			p.id.c_str());
}

// Hold only the delivery lock during network I/O. Retry with the same event
// ID.
bool deliver(const Lifecycle& config)
{
	string dir = queue_dir();
	if (config.endpoint.empty() || !admin::private_folder(dir))
		return true;
	admin::Descriptor lock(open((dir + "/.lock").c_str(),
		O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600));
	if (!trusted(lock.fd) || flock(lock.fd, LOCK_EX | LOCK_NB))
		return true;
	DIR* dp = opendir(dir.c_str());
	if (!dp)
		return false;
	Names files;
	while (dirent* e = readdir(dp)) {
		string key = e->d_name;
		size_t pos = key.find('-');
		if (pos != string::npos &&
			pos == key.find_first_not_of("0123456789") &&
			admin::version_id(key.substr(pos + 1)))
			files.insert(key);
	}
	closedir(dp);
	int sent = 0;
	for (const auto& name : files) {
		string path = dir + "/" + name;
		admin::Document event;
		if (!event.read_file(path))
			continue;
		acl::http_request http(config.endpoint.c_str(), 2, 2);
		http.request_header()
			.set_method("POST")
			.set_url(config.url.c_str())
			.set_keep_alive(false)
			.set_content_type("application/json");
		if (!http.request(event.text.data(), event.text.size()) ||
			http.http_status() < 200 ||
			http.http_status() >= 300 || unlink(path.c_str()))
			return false;
		if (++sent == 32)
			break;
	}
	return true;
}

// Only completed transactions are candidates. Never use a corrupt record as
// evidence of completion. The caller holds the normal writer lock.
bool prune(const Lifecycle& config)
{
	if (!config.count && !config.days)
		return true;
	Names ids;
	if (!directory(ids))
		return false;
	std::vector<admin::Backup> records;
	for (const auto& key : ids) {
		Plan p;
		if (!p.read(key) || p.updated <= 0 ||
			!contains("completed,rolled_back,rejected,cancelled",
				p.state))
			continue;
		struct stat st;
		if (lstat(p.path().c_str(), &st))
			continue;
		admin::Backup b;
		b.id = key;
		b.seconds = p.updated;
#ifdef __APPLE__
		b.nanos = st.st_mtimespec.tv_nsec;
#else
		b.nanos = st.st_mtim.tv_nsec;
#endif
		records.push_back(b);
	}
	std::sort(records.begin(), records.end());
	long long cutoff = time(NULL) - config.days * 86400;
	bool changed = false;
	for (size_t i = 0; i < records.size(); ++i) {
		const auto& b = records[i];
		if ((config.count && i >= (size_t)config.count) ||
			(config.days && b.seconds < cutoff)) {
			if (unlink((admin::releases_dir() + "/" + b.id)
				.c_str()))
				return false;
			changed = true;
		}
	}
	return !changed || admin::sync_dir(admin::releases_dir());
}

void publish_event(const Plan& p)
{
	notify(p);
	Lifecycle config;
	if (contains("completed,rolled_back,rejected,cancelled", p.state) &&
		config.read() && !prune(config))
		logger_error("release history pruning failed");
}

void prune_hourly(const Lifecycle& config, time_t& next)
{
	admin::Descriptor lock(open((filename() + ".lock").c_str(),
		O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600));
	if (trusted(lock.fd) && !flock(lock.fd, LOCK_EX | LOCK_NB)) {
		if (!prune(config))
			logger_error("release history "
				"pruning failed");
		next = time(NULL) + 3600;
	}
}

void maintenance(ACL_FIBER*, void*)
{
	time_t next = 0;
	for (;;) {
		acl::fiber::delay(1000);
		if (access(admin::releases_dir().c_str(), F_OK) ||
			access((filename() + ".rollout").c_str(), F_OK))
			continue;
		Lifecycle config;
		if (!config.read() ||
			!admin::private_folder(admin::releases_dir()))
			continue;
		if (time(NULL) >= next) {
			prune_hourly(config, next);
		}
		if (!deliver(config)) {
			logger_warn("release webhook unavailable; retrying");
			acl::fiber::delay(9000);
		}
	}
}
