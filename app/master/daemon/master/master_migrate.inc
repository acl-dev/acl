// Only use unreaped children from this master's ring. The event loop cannot
// reap or spawn during the transaction, so their PIDs cannot be recycled.
string current_dir(int pid)
{
	std::ifstream in(("/proc/" + decimal(pid) + "/cgroup").c_str());
	string line;
	while (std::getline(in, line))
		if (!line.compare(0, 4, "0::/")
			&& line.find("/../") == string::npos)
			return "/sys/fs/cgroup" + line.substr(3);
	return "";
}

bool fits(const string &dir, const string &key, long long amount)
{
	std::ifstream limit((dir + "/" + key + ".max").c_str());
	string maxval;
	if (!(limit >> maxval))
		return access((dir + "/" + key + ".max").c_str(), F_OK)
			&& errno == ENOENT;
	if (maxval == "max")
		return true;
	long long used;
	std::ifstream current((dir + "/" + key + ".current").c_str());
	return (current >> used) && atoll(maxval.c_str()) - used >= amount;
}

struct Child {
	ACL_MASTER_PROC *proc;
	string from, to;
	long long rss, count;
	bool moved;
	explicit Child(ACL_MASTER_PROC *p) : proc(p), moved(false) {}
};

static void retire_worker(const string &dir)
{
	master_monitor_detach(dir);
	if (rmdir(dir.c_str()))
		master_resource_retired(dir);
}

static bool no_children(const string &task)
{
	DIR *dir = opendir(task.c_str());
	if (!dir)
		return false;
	bool clean = true;
	while (dirent *t = readdir(dir)) {
		if (t->d_name[0] == '.')
			continue;
		string file = task + "/" + t->d_name + "/children";
		std::ifstream kids(file.c_str());
		int child;
		if (!kids || (kids >> child)) {
			clean = false;
			break;
		}
	}
	closedir(dir);
	return clean;
}

static bool exclusive_pids(
	const string &path, const std::set<int> &known, bool after)
{
	std::ifstream in((path + "/cgroup.procs").c_str());
	int pid;
	while (in >> pid)
		if (after || !known.count(pid))
			return false;
	return in.eof();
}
struct Migration {
	ACL_MASTER_SERV *s;
	ACL_MASTER_RESOURCE *old, *next;
	std::vector<Child> children;
	long long threads, memory;
	bool prepared;

	explicit Migration(ACL_MASTER_SERV *serv)
	    : s(serv), old(serv->resource), next(NULL), threads(0), memory(0),
	      prepared(false)
	{
	}

	~Migration()
	{
		if (!next)
			return;
		for (auto &c : children) {
			if (next->per_worker() && !c.to.empty()) {
				retire_worker(c.to);
			}
		}
		if (prepared)
			master_resource_release(next);
		else {
			cleanup(*next);
			delete next;
		}
	}

	bool inspect(ACL_MASTER_PROC *p, const string &home)
	{
		if (p->resource != old || p->pid <= 1 || p->pid == getpid())
			return false;
		Child c(p);
		c.from = current_dir(p->pid);
		string expected = old && !old->leaf.empty() ? old->leaf : home;
		if (old && old->per_worker()) {
			if (!workers.count(p->pid))
				return false;
			expected = workers.at(p->pid).path;
		}
		if (c.from.empty() || c.from != expected)
			return false;
		string base = "/proc/" + decimal(p->pid);
		std::ifstream in((base + "/status").c_str());
		string line;
		long long n = 0, rss = -1, parent = -1;
		while (std::getline(in, line)) {
			if (!line.compare(0, 8, "Threads:"))
				n = atoll(line.c_str() + 8);
			if (!line.compare(0, 6, "VmRSS:"))
				rss = atoll(line.c_str() + 6);
			if (!line.compare(0, 5, "PPid:"))
				parent = atoll(line.c_str() + 5);
		}
		if (parent != getpid() || !n || rss < 0)
			return false;
		if ((!old || old->leaf.empty()) && !no_children(base + "/task"))
			return false;
		c.rss = rss * 1024;
		c.count = n;
		threads += n;
		memory += rss * 1024;
		children.push_back(c);
		return true;
	}

	bool inventory()
	{
		ACL_RING_ITER iter;
		string home = current_dir(getpid());
		acl_ring_foreach(iter, &s->children)
		{
			ACL_MASTER_PROC *p =
				acl_ring_to_appl(iter.ptr, ACL_MASTER_PROC, me);
			if (!inspect(p, home))
				return false;
		}
		return children.size() == (size_t)s->total_proc
			&& exclusive(false);
	}

	bool exclusive(bool after)
	{
		if (!old || old->leaf.empty())
			return true;
		std::map<string, std::set<int>> paths;
		paths[old->leaf];
		for (const auto &c : children)
			paths[c.from].insert(c.proc->pid);
		for (const auto &path : paths) {
			if (!exclusive_pids(path.first, path.second, after))
				return false;
		}
		return true;
	}

	bool retained(const string &dir) const
	{
		if (!old)
			return false;
		const auto &dirs = old->dirs;
		return std::find(dirs.begin(), dirs.end(), dir) != dirs.end();
	}

	bool build(const string &name, const ACL_MASTER_RESOURCE *base = NULL)
	{
		if (!base)
			base = old;
		next = base ? new ACL_MASTER_RESOURCE(*base)
			    : new ACL_MASTER_RESOURCE();
		next->refs = 1;
		next->name = name;
		next->leaf.clear();
		next->dirs.clear();
		next->names.clear();
		next->alerts.group = next->worker_alerts.group = name;
		next->alerts.group_path.clear();
		next->alerts.conf = s->conf;
		next->alerts.executable = s->path;
		if (s->version)
			next->alerts.version = s->version;
		string dest = master_resource_instance();
		if (dest.empty() || master_resource_blocked(s->conf))
			return false;
		if (!name.empty())
			for (const auto &part : groups.at(name).lineage)
				dest += "/group-" + part;
		dest += "/" + master_resource_service_id(s->conf);
		struct stat st;
		if (leaves.count(dest) || !lstat(dest.c_str(), &st)
			|| errno != ENOENT)
			return false;
		if (!prepare(*next, s->conf, name, next->limits, true))
			return false;
		prepared = true;
		for (const string &dir : next->dirs) {
			if (retained(dir))
				continue;
			if (!fits(dir, "memory", memory)
				|| !fits(dir, "pids", threads))
				return false;
		}
		for (auto &c : children) {
			if (!next->per_worker()) {
				c.to = next->leaf;
				continue;
			}
			ACL_MASTER_RESOURCE worker(*next);
			string key = "pid:" + decimal(c.proc->pid);
			if (!master_policy_compose(key, worker.worker_limits))
				return false;
			string path;
			if (!create_worker(worker, path))
				return false;
			c.to = path;
			ResourceAlerts policy = next->worker_alerts;
			policy.pid = c.proc->pid;
			master_monitor_attach(path, policy, next->worker_limits,
				config_generation);
			master_live_limits(path)->effective =
				worker.worker_limits;
			if (!fits(path, "memory", c.rss)
				|| !fits(path, "pids", c.count))
				return false;
		}
		return true;
	}

	bool transfer()
	{
		for (auto &c : children) {
			int pid = c.proc->pid;
			string file = c.to + "/cgroup.procs";
			if (current_dir(pid) != c.from
				|| !write_control(file, decimal(pid)))
				return false;
			c.moved = true;
			if (current_dir(pid) != c.to)
				return false;
		}
		return exclusive(true);
	}

	bool rollback()
	{
		bool ok = true;
		for (const auto &c : children) {
			if (!c.moved)
				continue;
			int pid = c.proc->pid;
			string file = c.from + "/cgroup.procs";
			if (!write_control(file, decimal(pid))
				|| current_dir(pid) != c.from)
				ok = false;
		}
		return ok;
	}

	void publish()
	{
		for (size_t i = 0; i < next->names.size(); ++i)
			master_policy_move(next->names[i], next->dirs[i]);
		master_policy_move(s->conf, next->leaf);
		for (auto &c : children) {
			if (next->per_worker()) {
				master_worker_started(next, c.to, c.proc->pid);
			}
			if (old && old->per_worker())
				retire_worker(c.from);
			c.proc->resource = master_resource_retain(next);
			master_resource_release(old);
		}
		s->resource = next;
		next = NULL;
		master_resource_release(old);
	}
};

static bool staged_group(const string &file, const string &name)
{
	ACL_XINETD_CFG_PARSER *cfg = acl_xinetd_cfg_load(file.c_str());
	if (!cfg)
		return false;
	const char *key = "master_resource_group";
	const char *value = acl_xinetd_cfg_get(cfg, key);
	bool matches = name.empty();
	if (value)
		matches = value == name
			&& acl_array_size(acl_xinetd_cfg_get_ex(cfg, key)) == 1;
	acl_xinetd_cfg_free(cfg);
	return matches;
}

int migrate(Settings args, const string &name, bool check, const char *&msg)
{
	string path = args["path"], rev = args["revision"];
	args.erase("path");
	args.erase("revision");
	args.erase("group");
	if (!args.empty() || path.empty() || path[0] != '/')
		return 400;
	msg = "unknown target group or service";
	if (!name.empty()
		&& (!groups.count(name) || invalid_groups.count(name)))
		return 404;
	ACL_MASTER_SERV *s = acl_var_master_head;
	while (s && path != s->conf)
		s = s->next;
	if (!s)
		return 404;
	string before = s->resource ? s->resource->name : "";
	msg = "already in target group, stale revision or unsafe service file";
	File file;
	if (before == name || !file.load_service(path, rev))
		return 409;
	Settings field;
	field["master_resource_group"] = name;
	if (!file.stage(patch(file.text, field)))
		return 500;
	if (!staged_group(file.tmp, name))
		return 409;
	Migration migration(s);
	msg = "worker generation changed or untracked process present";
	if (!migration.inventory())
		return 409;
	msg = "cannot prepare destination or "
	"insufficient memory/tasks headroom";
	if (!migration.build(name))
		return 409;
	if (check)
		return 200;
	if (!migration.transfer() || !file.commit()) {
		msg = migration.rollback()
			? "migration rejected, previous binding restored"
			: "incomplete rollback, inspect worker cgroups";
		return 500;
	}
	migration.publish();
	return 200;
}
