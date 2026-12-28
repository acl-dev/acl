// Synchronous, single writer under the instance lock. The durable journal
// names both versions of each file. Its removal commits the whole set.
string journal()
{
	return string(acl_var_master_conf_dir) + "/.resource-move";
}

bool blocked()
{
	struct stat st;
	return !lstat(journal().c_str(), &st) || errno != ENOENT;
}

bool sync_folder(const string &dir)
{
	int fd = open(dir.c_str(), O_DIRECTORY | O_CLOEXEC | O_RDONLY);
	if (fd < 0) return false;
	bool ok = !fsync(fd);
	close(fd);
	return ok;
}

string identity(const string &path)
{
	struct stat st;
	if (lstat(path.c_str(), &st) || !S_ISREG(st.st_mode) || st.st_uid != geteuid()
		|| (st.st_mode & 0022) || st.st_nlink != 1) return "";
	return decimal(st.st_dev) + "-" + decimal(st.st_ino);
}

struct Version {
	string path, old, staged, initial, backup, replacement;
	bool restore() const
	{
		string dir = path.substr(0, path.rfind('/'));
		string prefix = dir + "/.acl-online-";
		if (old.find(prefix) || staged.find(prefix) || old.size() != prefix.size()+6
			|| staged.size() != prefix.size()+6 || old.find('/', prefix.size()) != string::npos
			|| staged.find('/', prefix.size()) != string::npos) return false;
		string current = identity(path);
		if (current == replacement) {
			if (identity(old) != backup || rename(old.c_str(), path.c_str())) return false;
		} else if (current != initial && current != backup) return false;
		return sync_folder(dir);
	}
	void clean() const
	{
		if (identity(old) == backup) unlink(old.c_str());
		if (identity(staged) == replacement) unlink(staged.c_str());
	}
};

typedef std::vector<std::unique_ptr<File> > Files;
struct Journal {
	std::vector<Version> entries;
	string id;
	bool start(Files &files)
	{
		File record;
		if (!master_resource_lock() || !record.load(journal(), true, "")) return false;
		std::ostringstream out;
		out << id << '\n';
		for (auto &file : files) {
			File prior;
			if (file->path.find_first_of("\r\n\t") != string::npos ||
				!prior.load(file->path, false, file->rev) || !prior.stage(file->text)
				|| !sync_folder(file->dir)) return false;
			Version v = {file->path, prior.tmp, file->tmp, identity(file->path),
				identity(prior.tmp), identity(file->tmp)};
			if (v.initial.empty() || v.backup.empty() || v.replacement.empty()) return false;
			entries.push_back(v);
			prior.tmp.clear();
			out << v.path << '\t' << v.old << '\t' << v.staged << '\t' << v.initial
				<< '\t' << v.backup << '\t' << v.replacement << '\n';
		}
		out << "end\n";
		if (!record.stage(out.str()) || blocked() ||
			rename(record.tmp.c_str(), record.path.c_str())) return false;
		record.tmp.clear();
		return sync_folder(record.dir);
	}
	~Journal()
	{
		if (!blocked()) for (const auto &v : entries) v.clean();
	}

	bool finish(bool undo)
	{
		if (undo) {
			bool restored = true;
			for (const auto &v : entries)
				if (!v.restore()) restored = false;
			if (!restored) return false;
		}
		if (unlink(journal().c_str())) return false;
		if (!sync_folder(acl_var_master_conf_dir))
			acl_msg_warn("resource migration journal directory sync failed");
		return true;
	}
};

bool recover()
{
	if (!blocked()) return true;
	File record;
	if (!master_resource_lock() || !record.load(journal(), false, "")) return false;
	Journal j;
	std::istringstream input(record.text);
	string line;
	if (!std::getline(input, j.id) || j.id.empty() || j.id.size() > 96) return false;
	while (std::getline(input, line) && line != "end") {
		Version v;
		std::istringstream row(line);
		if (!std::getline(row, v.path, '\t') || !std::getline(row, v.old, '\t')
			|| !std::getline(row, v.staged, '\t') || !std::getline(row, v.initial, '\t')
			|| !std::getline(row, v.backup, '\t') || !std::getline(row, v.replacement)
			|| v.path.empty() || v.path[0] != '/' || v.initial.empty()
			|| v.backup.empty() || v.replacement.empty()) return false;
		j.entries.push_back(v);
	}
	if (line != "end" || j.entries.empty() || !j.finish(true)) return false;
	master_policy_init();
	return master_topology_audit("migration_recovery", j.id, "startup", "", 200,
		"restored previous configuration after interruption", j.id);
}

struct Budget { long long rss = 0, tasks = 0; };

struct Batch {
	Files files;
	std::vector<std::unique_ptr<Migration> > moves;
	std::map<string, ResourceGroup> original;
	std::map<string, Budget> budgets;
	string before, after, affected;
	bool changed = false;

	~Batch()
	{
		if (changed) groups.swap(original);
	}

	bool add(ACL_MASTER_SERV *s, const string &name)
	{
		if (moves.size() >= 256) return false;
		moves.emplace_back(new Migration(s));
		Migration &m = *moves.back();
		if (!m.inventory() || !m.build(name)) return false;
		for (const auto &dir : m.next->dirs) {
			if (m.old && std::find(m.old->dirs.begin(), m.old->dirs.end(), dir)
				!= m.old->dirs.end()) continue;
			Budget &b = budgets[dir];
			b.rss += m.memory;
			b.tasks += m.threads;
			if (!fits(dir, "memory", b.rss) || !fits(dir, "pids", b.tasks)) return false;
		}
		affected += string(s->conf) + " [" + (m.old ? m.old->alerts.group_path : "")
			+ " -> " + m.next->alerts.group_path + "] ";
		return affected.size() <= 8192;
	}

	int tree(const string &id, Settings &args, const char *&msg)
	{
		string parent = args["parent"], rev = args["revision"];
		args.erase("parent");
		args.erase("revision");
		if (parent.empty() || !args.empty()) return 400;
		if (parent == "-") parent.clear();
		msg = "unknown group, same parent, cycle or depth above 16";
		if (!groups.count(id) || invalid_groups.count(id) ||
			(!parent.empty() && (!groups.count(parent) || invalid_groups.count(parent))))
			return 404;
		ResourceGroup &g = groups.at(id);
		if (parent == g.parent) return 409;
		before = g.alerts.group_path;
		std::vector<string> prefix;
		if (!parent.empty()) prefix = groups.at(parent).lineage;
		if (std::find(prefix.begin(), prefix.end(), id) != prefix.end()) return 409;
		original = groups;
		changed = true;
		g.parent = parent;
		std::set<string> subtree;
		for (auto &item : groups) {
			ResourceGroup &node = item.second;
			auto it = std::find(node.lineage.begin(), node.lineage.end(), id);
			if (it == node.lineage.end()) continue;
			if (invalid_groups.count(item.first)) return 409;
			subtree.insert(item.first);
			std::vector<string> path(prefix);
			path.insert(path.end(), it, node.lineage.end());
			if (path.size() > MASTER_GROUP_DEPTH) return 409;
			node.lineage.swap(path);
			node.alerts.group_path.clear();
			for (const auto &part : node.lineage) {
				if (!node.alerts.group_path.empty()) node.alerts.group_path += "/";
				node.alerts.group_path += part;
			}
		}
		after = g.alerts.group_path;
		msg = "group file missing, unsafe or out of sync";
		files.emplace_back(new File);
		File &f = *files.back();
		if (!f.load(g.alerts.conf, false, rev)) return 409;
		Settings values;
		values["resource_parent"] = parent;
		if (!f.stage(patch(f.text, values))) return 500;
		ACL_XINETD_CFG_PARSER *cfg = acl_xinetd_cfg_load(f.tmp.c_str());
		ResourceGroup check;
		string name, unused;
		bool valid = cfg && parse_limits(cfg, true, check.limits, name, unused,
			check.alerts, &check.parent) && name == id && check.parent == parent
			&& check.limits == g.limits;
		if (cfg) acl_xinetd_cfg_free(cfg);
		if (!valid) return 409;
		msg = "subtree inventory changed or aggregate capacity insufficient";
		for (ACL_MASTER_SERV *s = acl_var_master_head; s; s = s->next) {
			if (!s->resource || !subtree.count(s->resource->name)) continue;
			if (!add(s, s->resource->name)) return 409;
		}
		return 200;
	}

	int services(string name, Settings &args, const char *&msg)
	{
		if (name == "-") name.clear();
		msg = "unknown destination";
		if (!name.empty() && (!groups.count(name) || invalid_groups.count(name))) return 404;
		after = name.empty() ? "-" : groups.at(name).alerts.group_path;
		std::set<string> seen;
		for (int i = 0; i < 32; ++i) {
			string key = "path" + decimal(i), version = "revision" + decimal(i);
			if (!args.count(key)) break;
			string path = args[key], rev = args[version];
			args.erase(key);
			args.erase(version);
			msg = "invalid or repeated service";
			if (path.empty() || path[0] != '/' || !seen.insert(path).second) return 400;
			ACL_MASTER_SERV *s = acl_var_master_head;
			while (s && path != s->conf) s = s->next;
			if (!s) return 404;
			string from = s->resource ? s->resource->name : "";
			msg = "already in destination, stale revision or unsafe file";
			files.emplace_back(new File);
			File &f = *files.back();
			if (from == name || !f.load(path, false, rev)) return 409;
			Settings fields;
			fields["master_resource_group"] = name;
			if (!f.stage(patch(f.text, fields))) return 500;
			ACL_XINETD_CFG_PARSER *cfg = acl_xinetd_cfg_load(f.tmp.c_str());
			const char *v = cfg ? acl_xinetd_cfg_get(cfg, "master_resource_group") : NULL;
			bool valid = cfg && (v ? name == v && acl_array_size(
				acl_xinetd_cfg_get_ex(cfg, "master_resource_group")) == 1 : name.empty());
			if (cfg) acl_xinetd_cfg_free(cfg);
			if (!valid) return 409;
			msg = "worker inventory changed or aggregate capacity insufficient";
			if (!add(s, name)) return 409;
		}
		if (moves.empty() || !args.empty()) { msg = "expected path0 ... path31"; return 400; }
		return 200;
	}

	int execute(const string &tx, const char *&msg)
	{
		Journal log;
		log.id = tx;
		msg = "cannot persist rollback journal";
		if (!log.start(files)) return 500;
		bool ok = true;
		for (auto &m : moves)
			if (!m->transfer()) { ok = false; break; }
		if (ok) for (auto &f : files)
			if (!f->commit() || !sync_folder(f->dir)) { ok = false; break; }
		if (!ok || !log.finish(false)) {
			bool restored = log.finish(true);
			for (auto it = moves.rbegin(); it != moves.rend(); ++it)
				if (!(*it)->rollback()) restored = false;
			msg = restored ? "rolled back files and worker bindings"
				: "incomplete rollback; inspect files and worker cgroups";
			return 500;
		}
		for (auto &m : moves) m->publish();
		changed = false;
		msg = "committed";
		return 200;
	}
};

int batch(const string &cmd, Settings args, const string &source, const char *&msg, string &tx)
{
	static unsigned sequence;
	tx = decimal(time(NULL)) + "-" + decimal(getpid()) + "-" + decimal(++sequence);
	string id = args["group"], dry = args["check"], actor = args["operator"];
	args.erase("group");
	args.erase("check");
	args.erase("operator");
	if (!master_resource_valid_group(id) || (!dry.empty() && dry != "1")
		|| actor.size() > 128) return 400;
	string caller = source + (actor.empty() ? "" : " web/" + actor);
	Batch b;
	int status = cmd == "resource_group_move" ? b.tree(id, args, msg)
		: b.services(id, args, msg);
	if (status == 200 && !dry.empty()) msg = "preflight passed";
	if (status == 200 && dry.empty()) {
		if (!master_topology_audit(cmd, id, caller, b.affected, 102, "prepared", tx,
			b.before, b.after)) { msg = "cannot persist migration audit"; return 503; }
		status = b.execute(tx, msg);
	}
	if (!master_topology_audit(cmd, id, caller, b.affected, status, msg, tx, b.before, b.after))
		acl_msg_error("cannot save migration outcome %s", tx.c_str());
	return status;
}
