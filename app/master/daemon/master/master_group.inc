// Included by master_resource.cpp to share the quota parser and live bindings.
// A single atomic file operation is the commit point. Before it, recovery
// sees the original config. After it the normal startup loader sees the new
// one.
string revision(const struct stat &st)
{
	std::ostringstream out;
	out << st.st_dev << '-' << st.st_ino << '-' << st.st_size << '-'
	    << st.st_ctim.tv_sec << '-' << st.st_ctim.tv_nsec;
	return out.str();
}

struct File {
	string path, dir, tmp, rev, text;
	struct stat st;
	~File()
	{
		if (!tmp.empty())
			unlink(tmp.c_str());
	}

	bool load(const string &file, bool create, const string &expected)
	{
		path = file;
		dir = path.substr(0, path.rfind('/'));
		char real[PATH_MAX];
		if (!realpath(dir.c_str(), real) || dir != real
			|| stat(real, &st) || st.st_uid != geteuid()
			|| (st.st_mode & 0022))
			return false;
		if (create)
			return lstat(path.c_str(), &st) && errno == ENOENT;
		int fd = open(path.c_str(),
			O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
		if (fd < 0)
			return false;
		bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode)
			&& st.st_nlink == 1 && st.st_uid == geteuid()
			&& !(st.st_mode & 0022) && st.st_size <= 262144;
		if (ok) {
			rev = revision(st);
			char buf[4096];
			ssize_t n;
			while ((n = read(fd, buf, sizeof(buf))) > 0
				&& text.size() <= 262144)
				text.append(buf, n);
			ok = !n && text.size() == (size_t)st.st_size
				&& text.find('\0') == string::npos
				&& (expected.empty() || rev == expected);
		}
		close(fd);
		return ok;
	}

	// Keep the registered service identity, but stage and journal
	// changes in the physical directory, even for bin/../conf.
	bool load_service(const string &file, const string &expected)
	{
		if (file.empty() || file[0] != '/' || file.size() >= PATH_MAX)
			return false;
		std::istringstream input(file);
		string part, full;
		while (std::getline(input, part, '/')) {
			if (part.empty() || part == ".")
				continue;
			if (part == "..")
				full = full.substr(0, full.rfind('/'));
			else
				full += "/" + part;
		}
		// load rejects symlinks. Verify that collapsing ".." did
		// not change which file the service actually uses.
		struct stat info;
		return load(full, false, expected)
			&& !lstat(file.c_str(), &info)
			&& info.st_dev == st.st_dev && info.st_ino == st.st_ino;
	}

	bool stage(const string &next)
	{
		if (next.empty() || next.size() > 262144)
			return false;
		tmp = dir + "/.acl-online-XXXXXX";
		int fd = mkostemp(&tmp[0], O_CLOEXEC);
		if (fd < 0) {
			tmp.clear();
			return false;
		}
		bool ok = rev.empty()
			|| (!fchown(fd, st.st_uid, st.st_gid)
				&& !fchmod(fd, st.st_mode & 0777));
		ok = ok
			&& write(fd, next.data(), next.size())
				== (ssize_t)next.size()
			&& !fsync(fd);
		return !close(fd) && ok;
	}

	bool commit()
	{
		if (rev.empty()) {
			if (link(tmp.c_str(), path.c_str()))
				return false;
			unlink(tmp.c_str());
		} else {
			struct stat now;
			if (lstat(path.c_str(), &now) || revision(now) != rev)
				return false;
			int rc = tmp.empty()
				? unlink(path.c_str())
				: rename(tmp.c_str(), path.c_str());
			if (rc)
				return false;
		}
		tmp.clear();
		int fd = open(dir.c_str(), O_DIRECTORY | O_RDONLY | O_CLOEXEC);
		if (fd < 0 || fsync(fd))
			acl_msg_warn("resource: directory sync failed: %s",
				dir.c_str());
		if (fd >= 0)
			close(fd);
		return true;
	}
};

string trim(const string &s)
{
	size_t first = s.find_first_not_of(" \r\t\n");
	return first == string::npos
		? ""
		: s.substr(first, s.find_last_not_of(" \r\t\n") - first + 1);
}

static void append_fields(string &result, const Settings &fields,
	const string &indent, const string &newline)
{
	for (const auto &f : fields)
		if (!f.second.empty())
			result += indent + f.first + " = " + f.second + newline;
}
// Keep application settings, comments, CRLF and service block structure.
string patch(const string &text, Settings fields)
{
	std::istringstream in(text);
	string line, result,
		newline = text.find("\r\n") == string::npos ? "\n" : "\r\n";
	while (std::getline(in, line)) {
		string code = trim(line.substr(0, line.find('#')));
		size_t eq = code.find('=');
		string key = trim(code.substr(0, eq));
		for (size_t i = 0; i < key.size(); ++i)
			key[i] = tolower((unsigned char)key[i]);
		if (eq != string::npos && fields.count(key)) {
			string indent =
				line.substr(0, line.find_first_not_of(" \t"));
			if (!fields[key].empty())
				result += indent + key + " = " + fields[key];
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			if (line.find('#') != string::npos)
				result += " " + line.substr(line.find('#'));
			if (!fields[key].empty()
				|| line.find('#') != string::npos)
				result += newline;
			fields.erase(key);
			continue;
		}
		if (code == "}") {
			append_fields(result, fields, "\t", newline);
			fields.clear();
		}
		result += line + "\n";
	}
	append_fields(result, fields, "", newline);
	return result;
}

// Include stopped and disabled services: they are absent from the live list.
bool references(const string &path, const string &name)
{
	struct stat st;
	if (lstat(path.c_str(), &st) || !S_ISREG(st.st_mode)
		|| st.st_size > 262144)
		return true;
	std::ifstream input(path.c_str());
	string line;
	while (std::getline(input, line)) {
		line = line.substr(0, line.find('#'));
		size_t eq = line.find('=');
		if (eq != string::npos
			&& !strcasecmp(trim(line.substr(0, eq)).c_str(),
				"master_resource_group")
			&& trim(line.substr(eq + 1)) == name)
			return true;
	}
	return !input.eof();
}

bool on_disk(const string &name)
{
	if (*acl_var_master_service_file) {
		std::ifstream list(acl_var_master_service_file);
		string line;
		while (std::getline(list, line)) {
			string path =
				trim(line.substr(0, line.find_first_of("|#")));
			if (!path.empty() && references(path, name))
				return true;
		}
		if (!list.eof() && !access(acl_var_master_service_file, F_OK))
			return true;
	}
	if (!*acl_var_master_service_dir)
		return false;
	ACL_SCAN_DIR *scan = acl_scan_dir_open(
		acl_var_master_service_dir, acl_var_master_scan_subdir);
	if (!scan)
		return errno != ENOENT;
	string extensions = acl_var_master_file_exts;
	for (auto &c : extensions)
		if (c == ',' || c == ';')
			c = ' ';
	bool busy = false;
	while (const char *file = acl_scan_dir_next_file(scan)) {
		const char *dot = strrchr(file, '.');
		if (!dot)
			continue;
		std::istringstream suffixes(extensions);
		string ext;
		while (suffixes >> ext) {
			if (strcasecmp(dot + 1, ext.c_str() + (ext[0] == '.')))
				continue;
			busy = references(
				string(acl_scan_dir_path(scan)) + "/" + file,
				name);
			break;
		}
		if (busy)
			break;
	}
	acl_scan_dir_close(scan);
	return busy;
}

bool group_busy(const string &name)
{
	if (master_policy_saved(name) || on_disk(name))
		return true;
	for (const auto &g : groups)
		if (g.second.parent == name)
			return true;
	for (ACL_MASTER_SERV *s = acl_var_master_head; s; s = s->next)
		if (s->resource && s->resource->name == name)
			return true;
	return false;
}

int change_group(
	const string &cmd, const string &name, Settings args, const char *&msg)
{
	bool create = cmd == "resource_group_create",
	     remove = cmd == "resource_group_delete";
	string base = acl_var_master_resource_dir;
	msg = "missing group directory, conflicting name or invalid group";
	if (base.empty() || invalid_groups.count(name)
		|| create == !!groups.count(name))
		return 409;
	string path = create ? base + "/" + name + ".cf"
			     : groups.at(name).alerts.conf;
	if (args.count("file") && args["file"] != path)
		return 409;
	args.erase("file");
	File file;
	msg = "unsafe, stale or missing configuration";
	if (!file.load(path, create, args["revision"]))
		return 409;
	args.erase("revision");
	args.erase("group");
	if (!create) {
		ACL_XINETD_CFG_PARSER *prev = acl_xinetd_cfg_load(path.c_str());
		const char *key = prev
			? acl_xinetd_cfg_get(prev, "resource_group")
			: NULL;
		bool same = key && name == key;
		if (prev)
			acl_xinetd_cfg_free(prev);
		if (!same)
			return 409;
	}
	if (remove) {
		msg = "group has services, children or quota overrides";
		if (!args.empty())
			return 400;
		if (group_busy(name))
			return 409;
		if (!file.commit()) {
			msg = "delete failed";
			return 500;
		}
		groups.erase(name);
		return 200;
	}
	msg = "invalid group settings";
	string content;
	if (args.count("content")) {
		if (args.size() != 1)
			return 400;
		content = args["content"];
	} else {
		Settings fields;
		for (const auto &arg : args) {
			const char *allowed = "abcdefghijklmnopqrstuvwxyz_";
			size_t bad = arg.second.find_first_of("\r\n#");
			if (arg.first.find_first_not_of(allowed) != string::npos
				|| bad != string::npos)
				return 400;
			fields["resource_" + arg.first] = arg.second;
		}
		content = patch(
			create ? "resource_group = " + name + "\n" : file.text,
			fields);
	}
	std::istringstream lines(content);
	string line;
	while (std::getline(lines, line)) {
		line = trim(line);
		if (!line.empty() && line[0] != '#'
			&& (line.compare(0, 9, "resource_")
				|| line.find('=') == string::npos
				|| line.size() > 1024))
			return 400;
	}
	if (!file.stage(content))
		return 500;
	ResourceGroup candidate;
	string id, unused;
	ACL_XINETD_CFG_PARSER *cfg = acl_xinetd_cfg_load(file.tmp.c_str());
	if (!cfg)
		return 400;
	bool ok = parse_limits(cfg, true, candidate.limits, id, unused,
		candidate.alerts, &candidate.parent);
	acl_xinetd_cfg_free(cfg);
	if (!ok || id != name)
		return 400;
	if (!create && groups.at(name).parent != candidate.parent) {
		msg = "online reparenting is not supported";
		return 409;
	}
	if (!candidate.parent.empty()) {
		if (!groups.count(candidate.parent)
			|| invalid_groups.count(candidate.parent))
			return 400;
		candidate.lineage = groups.at(candidate.parent).lineage;
	}
	if (candidate.lineage.size() >= MASTER_GROUP_DEPTH)
		return 400;
	candidate.lineage.push_back(name);
	candidate.alerts.conf = path;
	candidate.alerts.executable = "acl_master";
	string dir = master_resource_instance();
	Settings effective = candidate.limits;
	if (dir.empty() || !master_policy_compose(name, effective))
		return 409;
	Settings required = effective;
	if (candidate.alerts.oom)
		required["memory.events"] = "";
	for (const string &part : candidate.lineage) {
		if (!candidate.alerts.group_path.empty())
			candidate.alerts.group_path += "/";
		candidate.alerts.group_path += part;
		if (!create && master_live_limits(dir + "/group-" + part)
			&& !enable(dir, required))
			return 409;
		dir += "/group-" + part;
	}
	ResourceLimits *live = master_live_limits(dir);
	Settings previous;
	ResourceTarget target;
	target.path = dir;
	if (cmd == "resource_config_check") {
		Changes plan;
		msg = "controller unavailable or unsafe group quota";
		return !live || plan_live(dir, effective, plan) ? 200 : 409;
	}
	if (live) {
		previous = live->effective;
		Settings next = effective;
		int rc = master_apply_limits(target, next, msg);
		if (rc != 200)
			return rc;
	}
	if (!file.commit()) {
		const char *why = NULL;
		msg = live && master_apply_limits(target, previous, why) != 200
			? "file commit and quota rollback failed"
			: "file commit failed";
		return 500;
	}
	groups[name] = candidate;
	if (live) {
		live->configured = candidate.limits;
		master_monitor_attach(dir, candidate.alerts, candidate.limits,
			config_generation);
		master_monitor_detach(dir);
	}
	return 200;
}
