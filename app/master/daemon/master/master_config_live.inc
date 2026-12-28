// Service configuration transactions share the topology writer and its lock.
// Before the single atomic rename, startup always sees the previous baseline.
// After it, startup composes the new file with the durable policy layers.
static bool split_config(const string &text, string &other, Settings &fields)
{
	std::istringstream lines(text);
	string line;
	while (std::getline(lines, line)) {
		string code = trim(line.substr(0, line.find('#')));
		size_t eq = code.find('=');
		string key = trim(code.substr(0, eq));
		for (char &ch : key)
			ch = tolower((unsigned char)ch);
		if (eq == string::npos || !online_key(key)) {
			if (!code.empty())
				other += line + "\n";
			continue;
		}
		string value = trim(code.substr(eq + 1));
		if (value.empty() || value.size() > 128
			|| !fields.emplace(key, value).second)
			return false;
	}
	return true;
}

static bool candidate_text(File &f, Settings args, string &text)
{
	if (args.count("content")) {
		if (args.size() != 1)
			return false;
		text = args.at("content");
	} else {
		Settings edits;
		for (const auto &kv : args) {
			string key = kv.first;
			if (key.compare(0, 7, "master_"))
				key = "master_" + key;
			size_t bad = kv.second.find_first_of("\r\n#");
			if (!online_key(key) || edits.count(key)
				|| bad != string::npos)
				return false;
			edits[key] = kv.second == "-" ? "" : kv.second;
		}
		text = edits.empty() ? f.text : patch(f.text, edits);
	}
	string before, after;
	Settings prev, next;
	return split_config(f.text, before, prev)
		&& split_config(text, after, next) && before == after;
}

static bool parse_candidate(ACL_MASTER_SERV *s, File &file,
	ACL_MASTER_RESOURCE &r)
{
	ACL_MASTER_SERV copy = *s;
	copy.resource = NULL;
	ACL_XINETD_CFG_PARSER *cfg = acl_xinetd_cfg_load(file.tmp.c_str());
	if (!cfg)
		return false;
	bool ok = master_resource_load(&copy, cfg);
	acl_xinetd_cfg_free(cfg);
	if (!ok)
		return false;
	if (copy.resource) {
		r = *copy.resource;
		delete copy.resource;
	} else {
		r.alerts.conf = r.worker_alerts.conf = s->conf;
		r.alerts.executable = r.worker_alerts.executable = s->path;
	}
	// Never pick up unrelated process settings from a saved file.
	const ACL_MASTER_RESOURCE *old = s->resource;
	r.parent_signal = old ? old->parent_signal : 0;
	r.oom_score_adj = old ? old->oom_score_adj : "";
	r.pinned = old && old->pinned;
	if (r.pinned)
		r.cpus = old->cpus;
	// Keep existing PID bindings when the last default is cleared.
	if (old && old->per_worker())
		r.alerts.has_workers = true;
	return true;
}

static bool headroom(const Settings &limits, long long rss, long long tasks)
{
	auto memory = limits.find("memory.max");
	auto pids = limits.find("pids.max");
	if (memory != limits.end()) {
		long long bytes = atoll(memory->second.c_str());
		if (bytes - bytes % getpagesize() < rss)
			return false;
	}
	return pids == limits.end() || atoll(pids->second.c_str()) >= tasks;
}

static bool restore_changes(const Changes &changes)
{
	bool ok = true;
	for (auto i = changes.rbegin(); i != changes.rend(); ++i)
		if (!write_control(i->path, i->before))
			ok = false;
	return ok;
}

struct Reconfigure {
	Migration move;
	ACL_MASTER_RESOURCE next = {};
	Settings service, required;
	std::map<int, Settings> defaults;
	Changes changes;
	bool split = false;
	explicit Reconfigure(ACL_MASTER_SERV *s) : move(s) {}

	bool compose()
	{
		service = next.limits;
		if (!master_policy_compose(move.s->conf, service))
			return false;
		required = service;
		if (next.alerts.oom || next.worker_alerts.oom)
			required["memory.events"] = "";
		if (!next.per_worker())
			return true;
		required.insert(next.worker_limits.begin(),
			next.worker_limits.end());
		for (const auto &c : move.children) {
			int pid = c.proc->pid;
			Settings &limits = defaults[pid];
			limits = next.worker_limits;
			string key = "pid:" + decimal(pid);
			if (!master_policy_compose(key, limits)
				|| !headroom(limits, c.rss, c.count))
				return false;
			required.insert(limits.begin(), limits.end());
		}
		return true;
	}

	bool plan()
	{
		auto &r = *move.old;
		if (!enable(r.instance, required))
			return false;
		for (const auto &dir : r.dirs)
			if (!enable(dir, required))
				return false;
		auto *live = master_live_limits(r.leaf);
		if (!live)
			return false;
		const char *key = "memory.max";
		auto old = live->effective.find(key);
		if (service.count(key) && (old == live->effective.end()
			|| service.at(key) != old->second)
			&& !headroom(service, move.memory, move.threads))
			return false;
		if (!plan_live(r.leaf, service, changes))
			return false;
		if (!next.per_worker())
			return true;
		split = !r.per_worker();
		if (split)
			return true;
		if (!enable(r.leaf, required))
			return false;
		for (const auto &c : move.children)
			if (!plan_live(c.from, defaults[c.proc->pid], changes))
				return false;
		return true;
	}

	// A populated cgroup cannot delegate controllers. First put every
	// worker in its own empty child, then enable controllers on the parent.
	bool separate()
	{
		ACL_MASTER_RESOURCE empty(*move.old);
		empty.worker_limits.clear();
		for (auto &c : move.children) {
			if (!create_worker(empty, c.to)) {
				c.to.clear();
				return false;
			}
		}
		if (!move.transfer() || !enable(empty.leaf, required))
			return false;
		for (const auto &c : move.children)
			if (!plan_changes(c.to, defaults[c.proc->pid], changes))
				return false;
		return true;
	}

	bool undo_split()
	{
		string path = move.old->leaf + "/cgroup.subtree_control";
		std::ifstream control(path.c_str());
		string name, disable;
		while (control >> name)
			disable += " -" + name;
		bool ok = disable.empty()
			|| write_control(path, disable.substr(1));
		if (!move.rollback())
			ok = false;
		for (auto &c : move.children)
			if (!c.to.empty() && rmdir(c.to.c_str()))
				ok = false;
		return ok;
	}

	void publish()
	{
		auto &r = *move.old;
		r.limits = next.limits;
		r.worker_limits = next.worker_limits;
		r.base_fields = next.base_fields;
		next.alerts.group_path = r.alerts.group_path;
		next.worker_alerts.group_path = r.alerts.group_path;
		r.alerts = next.alerts;
		r.worker_alerts = next.worker_alerts;
		master_monitor_attach(r.leaf, r.alerts, r.limits,
			config_generation);
		master_live_limits(r.leaf)->effective = service;
		master_monitor_detach(r.leaf);
		if (!r.per_worker())
			return;
		leaves.at(r.leaf).per_worker = true;
		for (const auto &c : move.children) {
			const string &dir = split ? c.to : c.from;
			ResourceAlerts alerts = r.worker_alerts;
			alerts.pid = c.proc->pid;
			master_monitor_attach(dir, alerts, r.worker_limits,
				config_generation);
			auto *live = master_live_limits(dir);
			live->effective = defaults[alerts.pid];
			if (split)
				master_worker_started(&r, dir, alerts.pid);
			else
				master_monitor_detach(dir);
		}
	}

	int execute(File &file, bool check, const char *&msg)
	{
		msg = "worker inventory changed or unsafe quota";
		if (!move.inventory() || !compose())
			return 409;
		if (!move.old || move.old->leaf.empty()
			|| next.name != move.old->name) {
			if (!headroom(service, move.memory, move.threads)
				|| !move.build(next.name, &next))
				return 409;
			if (check)
				return 200;
			if (!move.transfer() || !file.commit()) {
				msg = move.rollback() ? "migration rolled back"
				: "incomplete migration rollback";
				return 500;
			}
			move.publish();
			return 200;
		}
		if (!plan())
			return 409;
		if (check)
			return 200;
		bool failed = false;
		bool applied = (!split || separate())
			&& apply_changes(changes, &failed);
		if (!applied || !file.commit()) {
			if (applied && !restore_changes(changes))
				failed = true;
			if (split && !undo_split())
				failed = true;
			msg = failed ? "incomplete quota rollback"
				: "quota transaction rolled back";
			return 500;
		}
		publish();
		return 200;
	}
};

static int service_config(const string &path, Settings args, bool check,
	const char *&msg)
{
	ACL_MASTER_SERV *s = acl_var_master_head;
	while (s && path != s->conf)
		s = s->next;
	msg = "unknown service";
	if (!s)
		return 404;
	File file;
	msg = "unsafe or stale service configuration";
	if (!file.load_service(path, args["revision"]))
		return 409;
	args.erase("revision");
	args.erase("path");
	string text;
	msg = "only quota, alert and group settings can be applied live";
	if (!candidate_text(file, args, text))
		return 400;
	msg = "cannot stage service configuration";
	if (!file.stage(text))
		return 500;
	Reconfigure update(s);
	msg = "invalid resource settings or unknown group";
	if (!parse_candidate(s, file, update.next))
		return 400;
	return update.execute(file, check, msg);
}

// Record the loaded baseline, never the service file or credentials.
static string snapshot(const string &target, bool service)
{
	if (!service) {
		auto group = groups.find(target);
		if (group == groups.end())
			return "";
		const auto &a = group->second.alerts;
		string result = "alert_cpu_percent=" + decimal(a.cpu)
			+ " alert_memory_percent=" + decimal(a.memory)
			+ " alert_tasks_percent=" + decimal(a.tasks)
			+ " alert_oom=" + decimal(a.oom);
		for (const auto &item : group->second.limits)
			result += " " + item.first + "=" + item.second;
		return result;
	}
	for (ACL_MASTER_SERV *s = acl_var_master_head; s; s = s->next) {
		if (target != s->conf || !s->resource)
			continue;
		auto &r = *s->resource;
		string result = "master_resource_group=" + r.name
			+ " " + r.base_fields;
		std::replace(result.begin(), result.end(), '\n', ' ');
		return trim(result);
	}
	return "";
}

int update_config(const string &cmd, Settings args, const string &source,
	const char *&msg, string &tx)
{
	bool check = cmd == "resource_config_check";
	bool service = args.count("path");
	string target = service ? args.at("path") : args["group"];
	string actor = args["operator"];
	args.erase("operator");
	msg = "invalid configuration target";
	if (target.empty() || actor.size() > 128
		|| (service && (target[0] != '/' || args.count("group")))
		|| (!service && !master_resource_valid_group(target)))
		return 400;
	string caller = source + (actor.empty() ? "" : " web/" + actor);
	static unsigned seq;
	tx = "config-" + decimal(time(NULL)) + "-" + decimal(getpid())
		+ "-" + decimal(++seq);
	string revision = args["revision"];
	string before = snapshot(target, service);
	if (!check && !master_topology_audit(cmd, target, caller,
			      revision, 102, "prepared", tx, before)) {
		msg = "audit unavailable";
		return 503;
	}
	int status = service ? service_config(target, args, check, msg)
			     : change_group(cmd, target, args, msg);
	if (status == 200)
		msg = check ? "preflight passed" : "applied and saved";
	if (!master_topology_audit(cmd, target, caller, revision, status, msg,
		    tx, before, snapshot(target, service)))
		acl_msg_error("cannot audit config outcome %s", tx.c_str());
	return status;
}
