#include "stdafx.h"
#include "master_params.h"
#include "master_resource.h"
#include "master_stats.h"
#include <dirent.h>
#include <algorithm>
#include <map>
#include <string>
#include <limits.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#include <signal.h>
#ifdef __linux__
#include <sys/prctl.h>
#include <sched.h>
#include <sys/vfs.h>
#include <fcntl.h>
#endif

using std::string;
typedef ResourceSettings Settings;
static unsigned config_generation;

// Resolve independently of directory order. Live services retain their
// actual hierarchy across reloads, including failed configuration changes.
struct ResourceGroup {
	string parent;
	std::vector<string> lineage;
	Settings limits;
	ResourceAlerts alerts;
};

struct ACL_MASTER_RESOURCE {
	unsigned refs;
	ResourceAlerts alerts;
	string name;
	// Empty inherits the master value. "0" resets it.
	string oom_score_adj;
	int parent_signal;
	Settings limits;
	string instance, leaf;
	Settings worker_limits;
	string base_fields;
	ResourceAlerts worker_alerts;
	bool per_worker() const { return alerts.has_workers; }
	std::vector<string> names, dirs;
#ifdef __linux__
	cpu_set_t cpus;
	bool pinned;
#endif
};

static std::map<string, ResourceGroup> groups;
static std::set<string> invalid_groups;

static string decimal(long long value)
{
	char buf[32];
	snprintf(buf, sizeof(buf), "%lld", value);
	return buf;
}

static bool number(const char *value, long long minval, long long maxval,
	long long &result, bool memory = false)
{
	if (*value < '0' || *value > '9') {
		return false;
	}
	char *end;
	errno = 0;
	long long n = strtoll(value, &end, 10);
	if (errno || n < minval || n > maxval) {
		return false;
	}
	if (*end) {
		if (!memory || (end[1] && strcasecmp(end + 1, "iB"))) {
			return false;
		}
		const char *units = "KMG";
		const char *unit = strchr(units, toupper((unsigned char)*end));
		if (!unit) {
			return false;
		}
		int shift = 10 * (1 + (int)(unit - units));
		if (n > (maxval >> shift)) {
			return false;
		}
		n <<= shift;
	}
	result = n;
	return true;
}

// Hundredths of one percent, without floating point or locale-dependent
// parsing.
static bool cpu_percent(const string &value, long long &result)
{
	size_t dot = value.find('.');
	long long whole, fraction = 0;
	if (!number(value.substr(0, dot).c_str(), 0, INT_MAX, whole))
		return false;
	if (dot != string::npos) {
		string digits = value.substr(dot + 1);
		if (digits.size() > 2
			|| !number(digits.c_str(), 0, 99, fraction))
			return false;
		if (digits.size() == 1)
			fraction *= 10;
	}
	result = whole * 100 + fraction;
	return result > 0;
}

bool master_resource_valid_group(const string &name)
{
	return !name.empty() && name.size() <= 128 && name[0] != '.'
		&& name.find_first_not_of(
			   "abcdefghijklmnopqrstuvwxyz"
			   "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-")
		== string::npos;
}

static bool quota_key(const string &key)
{
	return key == "cpu_percent" || key == "cpu_period_us"
		|| key == "cpu_burst_us" || key == "cpu_weight"
		|| key == "tasks_max" || key == "memory_oom_group"
		|| key == "memory_max" || key == "memory_high"
		|| key == "memory_swap_max" || key == "memory_low"
		|| key == "memory_min";
}

#ifdef __linux__
static bool online_field(const string &field)
{
	return quota_key(field) || field == "alert_cpu_percent"
		|| field == "alert_memory_percent"
		|| field == "alert_tasks_percent" || field == "alert_oom";
}

static bool online_key(const string &key)
{
	if (key == "master_resource_group")
		return true;
	if (key.compare(0, 7, "master_"))
		return false;
	return online_field(key.substr(
		key.compare(0, 14, "master_worker_") ? 7 : 14));
}
#endif

static bool parse_quota(string field, const char *val, Settings &out,
	long long &percent, long long &period)
{
	long long n = 0;
	bool ok = false;
	if (field == "cpu_percent") {
		ok = cpu_percent(val, percent);
	} else if (field == "cpu_period_us") {
		ok = number(val, 1000, 1000000, period);
	} else if (field == "cpu_burst_us") {
		ok = number(val, 0, LLONG_MAX, n);
		out["cpu.max.burst"] = decimal(n);
	} else if (field == "cpu_weight") {
		ok = number(val, 1, 10000, n);
		if (ok)
			out["cpu.weight"] = decimal(n);
	} else if (field == "tasks_max") {
		ok = number(val, 1, INT_MAX, n);
		if (ok)
			out["pids.max"] = decimal(n);
	} else if (field == "memory_oom_group") {
		ok = !strcasecmp(val, "yes") || !strcasecmp(val, "no");
		out["memory.oom.group"] = !strcasecmp(val, "yes") ? "1" : "0";
	} else if (field == "memory_max" || field == "memory_high"
		|| field == "memory_swap_max" || field == "memory_low"
		|| field == "memory_min") {
		ok = number(
			val, field == "memory_max" ? 1 : 0, LLONG_MAX, n, true);
		if (ok) {
			std::replace(field.begin(), field.end(), '_', '.');
			out[field] = decimal(n);
		}
	}
	return ok;
}

static bool finish_quota(Settings &out, long long percent, long long period)
{
	if (out.count("memory.high") && out.count("memory.max")
		&& atoll(out["memory.high"].c_str())
			> atoll(out["memory.max"].c_str()))
		return false;
	if (percent) {
		long long quota = percent * period / 10000;
		if (quota < 1000)
			return false;
		out["cpu.max"] = decimal(quota) + " " + decimal(period);
	}
	if (out.count("cpu.max") && out["cpu.max"].empty())
		return false;
	return !out.count("cpu.max.burst")
		|| (out.count("cpu.max")
			&& atoll(out["cpu.max.burst"].c_str())
				<= atoll(out["cpu.max"].c_str()));
}

static bool parse_limits(ACL_XINETD_CFG_PARSER *cfg, bool group, Settings &out,
	string &name, string &affinity, ResourceAlerts &alerts,
	string *parent = NULL, bool worker = false)
{
	const char *prefix =
		group ? "resource_" : worker ? "master_worker_" : "master_";
	long long percent = 0, period = 100000;
	for (int i = 0; i < acl_xinetd_cfg_size(cfg); ++i) {
		char *key, *val;
		if (acl_xinetd_cfg_index(cfg, i, &key, &val) < 0 || !key
			|| !val) {
			return false;
		}
		if (strncasecmp(key, prefix, strlen(prefix))) {
			if (group) {
				return false;
			}
			continue;
		}
		string field(key + strlen(prefix));
		for (size_t j = 0; j < field.size(); ++j) {
			field[j] = (char)tolower((unsigned char)field[j]);
		}
		long long n;
		bool ok;
		if (!worker && field == (group ? "group" : "resource_group")) {
			name = val;
			ok = master_resource_valid_group(name);
		} else if (group && field == "parent" && parent) {
			*parent = val;
			ok = master_resource_valid_group(*parent);
		} else if (!group && !worker && field == "resource_scope") {
			ok = !strcasecmp(val, "service")
				|| !strcasecmp(val, "process");
		} else if (!group && !worker && field == "cpu_affinity") {
			affinity = val;
			ok = !affinity.empty();
		} else if (field == "alert_cpu_percent"
			|| field == "alert_memory_percent"
			|| field == "alert_tasks_percent") {
			ok = number(val, 0, 100, n);
			if (ok && field == "alert_cpu_percent")
				alerts.cpu = (int)n;
			if (ok && field == "alert_memory_percent")
				alerts.memory = (int)n;
			if (ok && field == "alert_tasks_percent")
				alerts.tasks = (int)n;
		} else if (field == "alert_oom") {
			ok = !strcasecmp(val, "yes") || !strcasecmp(val, "no");
			alerts.oom = !strcasecmp(val, "yes");
		} else if (field == "alert_notify_addr") {
			alerts.address = val;
			ok = !alerts.address.empty();
		} else if (field == "alert_notify_recipients") {
			alerts.recipients = val;
			ok = !alerts.recipients.empty();
		} else if (quota_key(field)) {
			ok = parse_quota(field, val, out, percent, period);
			if (field == "cpu_period_us")
				out["cpu.max"] = "";
		} else if (group || worker
			|| field.compare(0, 9, "resource_") == 0) {
			ok = false;
		} else {
			// The existing parser handles other master settings.
			continue;
		}
		if (!ok
			|| acl_array_size(acl_xinetd_cfg_get_ex(cfg, key))
				!= 1) {
			acl_msg_error(
				"invalid or duplicate resource field %s=%s",
				key, val);
			return false;
		}
	}
	if (!finish_quota(out, percent, period))
		return false;
	if ((alerts.cpu && !out.count("cpu.max"))
		|| (alerts.memory && !out.count("memory.max"))
		|| (alerts.tasks && !out.count("pids.max"))) {
		acl_msg_error(
			"resource alert requires a matching "
			"limit at the same level");
		return false;
	}
	alerts.is_group = group;
	alerts.group = name;
	return !group || !name.empty();
}

static void resolve_group(const string &name, ResourceGroup &g)
{
	std::set<string> seen;
	string id = name;
	while (!id.empty()) {
		std::map<string, ResourceGroup>::const_iterator ancestor =
			groups.find(id);
		const char *error = NULL;
		if (ancestor == groups.end() || invalid_groups.count(id))
			error = "unknown or invalid group";
		else if (!seen.insert(id).second)
			error = "parent cycle";
		else if (g.lineage.size() >= MASTER_GROUP_DEPTH)
			error = "too many levels";
		if (error) {
			acl_msg_error("resource group %s: %s at %s",
				name.c_str(), error, id.c_str());
			invalid_groups.insert(name);
			break;
		}
		g.lineage.push_back(id);
		id = ancestor->second.parent;
	}
	std::reverse(g.lineage.begin(), g.lineage.end());
	for (size_t i = 0; i < g.lineage.size(); ++i) {
		if (i)
			g.alerts.group_path += "/";
		g.alerts.group_path += g.lineage[i];
	}
}

void master_resource_groups_load()
{
	master_policy_init();
	++config_generation;
	groups.clear();
	invalid_groups.clear();
	const char *dir = acl_var_master_resource_dir;
	if (!*dir) {
		return;
	}
	DIR *dp = opendir(dir);
	if (!dp) {
		acl_msg_error(
			"resource directory %s: %s", dir, strerror(errno));
		return;
	}
	struct dirent *de;
	while ((de = readdir(dp)) != NULL) {
		const char *ext = strrchr(de->d_name, '.');
		if (*de->d_name == '.' || !ext
			|| (strcmp(ext, ".cf") && strcmp(ext, ".conf"))) {
			continue;
		}
		string path = string(dir) + "/" + de->d_name;
		struct stat st;
		ACL_XINETD_CFG_PARSER *cfg =
			lstat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode)
			? acl_xinetd_cfg_load(path.c_str())
			: NULL;
		ResourceGroup group;
		string name, unused;
		if (!cfg
			|| !parse_limits(cfg, true, group.limits, name, unused,
				group.alerts, &group.parent)
			|| groups.count(name)) {
			acl_msg_error(
				"invalid or duplicate resource group in %s",
				path.c_str());
			const char *id = cfg
				? acl_xinetd_cfg_get(cfg, "resource_group")
				: NULL;
			if (id)
				invalid_groups.insert(id);
		} else {
			group.alerts.conf = path;
			group.alerts.executable = "acl_master";
			groups[name] = group;
		}
		if (cfg)
			acl_xinetd_cfg_free(cfg);
	}
	closedir(dp);

	for (auto &entry : groups)
		resolve_group(entry.first, entry.second);
}

#ifdef __linux__
static bool parse_affinity(const string &list, cpu_set_t &cpus)
{
	cpu_set_t allowed;
	if (sched_getaffinity(0, sizeof(allowed), &allowed) < 0) {
		return false;
	}
	CPU_ZERO(&cpus);
	size_t pos = 0;
	for (;;) {
		size_t comma = list.find(',', pos);
		string range = list.substr(pos, comma - pos);
		size_t dash = range.find('-');
		long long first, last;
		if (!number(range.substr(0, dash).c_str(), 0, CPU_SETSIZE - 1,
			    first)) {
			return false;
		}
		last = first;
		if (dash != string::npos
			&& !number(range.c_str() + dash + 1, first,
				CPU_SETSIZE - 1, last)) {
			return false;
		}
		for (int i = (int)first; i <= last; ++i) {
			if (!CPU_ISSET(i, &allowed) || CPU_ISSET(i, &cpus))
				return false;
			CPU_SET(i, &cpus);
		}
		if (comma == string::npos)
			return true;
		pos = comma + 1;
	}
}

static string path_id(const char *path)
{
	char buf[32];
	snprintf(buf, sizeof(buf), "%016llx",
		(unsigned long long)acl_hash_crc64(path, strlen(path)));
	return buf;
}

static bool write_control(const string &path, const string &value)
{
	int fd = open(path.c_str(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
	if (fd >= 0) {
		ssize_t n;
		do {
			n = write(fd, value.data(), value.size());
		} while (n < 0 && errno == EINTR);
		int err = n < 0 ? errno : EIO;
		close(fd);
		if (n == (ssize_t)value.size())
			return true;
		errno = err;
	}
	acl_msg_error("resource: write %s = %s: %s", path.c_str(),
		value.c_str(), strerror(errno));
	return false;
}

static bool make_dir(const string &path)
{
	struct stat st;
	if (mkdir(path.c_str(), 0755) == 0)
		return true;
	if (errno == EEXIST && lstat(path.c_str(), &st) == 0
		&& S_ISDIR(st.st_mode) && st.st_uid == geteuid()
		&& !(st.st_mode & 0022)) {
		return true;
	}
	acl_msg_error("resource: cannot create or trust %s: %s", path.c_str(),
		strerror(errno));
	return false;
}

static string controllers(const Settings &limits)
{
	std::set<string> names;
	for (Settings::const_iterator it = limits.begin(); it != limits.end();
		++it) {
		names.insert(it->first.substr(0, it->first.find('.')));
	}
	string result;
	for (std::set<string>::iterator it = names.begin(); it != names.end();
		++it) {
		if (!result.empty())
			result += " ";
		result += "+" + *it;
	}
	return result;
}

static bool enable(const string &dir, const Settings &limits)
{
	string control = dir + "/cgroup.subtree_control";
	if (!limits.empty() && !write_control(control, controllers(limits)))
		return false;
	// Optional accounting must never prevent a service from starting.
	if (!acl_var_master_monitor_all)
		return true;
	FILE *fp = fopen((dir + "/cgroup.controllers").c_str(), "r");
	if (fp) {
		char token[64];
		while (fscanf(fp, "%63s", token) == 1) {
			string name(token);
			if (name == "cpu" || name == "memory" || name == "pids"
				|| name == "io")
				write_control(control, "+" + name);
		}
		fclose(fp);
	}
	return true;
}

// Restore removed limits on reload. Snapshot every target before the first
// write, including burst credit (the kernel checks it against the quota).
struct Change {
	string path, before, after;
	Change(const string &p, const string &b, const string &a)
	    : path(p), before(b), after(a)
	{
	}
};

typedef std::vector<Change> Changes;

static bool safe_limit(
	const string &dir, const string &key, const string &target, bool online)
{
	string path = dir + "/" + key;
	string current = dir + "/" + key.substr(0, key.size() - 3) + "current";
	FILE *usage = fopen(current.c_str(), "r");
	unsigned long long bytes;
	bool valid = usage && fscanf(usage, "%llu", &bytes) == 1;
	if (usage)
		fclose(usage);
	unsigned long long ceiling = strtoull(target.c_str(), NULL, 10);
	if (online && key != "pids.max") {
		ceiling -= ceiling % (unsigned long long)getpagesize();
		if (!ceiling && key == "memory.max")
			valid = false;
	}
	if (!valid || bytes > ceiling) {
		acl_msg_error("resource: cannot safely set %s to %s; check %s",
			path.c_str(), target.c_str(), current.c_str());
		return false;
	}
	return true;
}

static bool plan_changes(const string &dir, const Settings &limits,
	Changes &plan, const std::set<string> *only = NULL)
{
	static const struct {
		const char *key, *initial;
	} files[] = { { "cpu.max.burst", "0" }, { "cpu.max", "max 100000" },
		{ "cpu.weight", "100" }, { "pids.max", "max" },
		{ "memory.oom.group", "0" }, { "memory.swap.max", "max" },
		{ "memory.low", "0" }, { "memory.min", "0" },
		{ "memory.high", "max" }, { "memory.max", "max" } };
	string burst, old_burst;
	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); ++i) {
		string key = files[i].key;
		if (only && !only->count(key))
			continue;
		string path = dir + "/" + key;
		Settings::const_iterator it = limits.find(files[i].key);
		bool specified = it != limits.end();
		string target = specified ? it->second : files[i].initial;
		FILE *fp = fopen(path.c_str(), "r");
		if (!fp && errno == ENOENT
			&& (!specified
				|| (key == "cpu.max.burst" && target == "0")))
			continue;
		char buf[128];
		if (!fp || !fgets(buf, sizeof(buf), fp)) {
			acl_msg_error("resource: read %s: %s", path.c_str(),
				strerror(errno));
			if (fp)
				fclose(fp);
			return false;
		}
		fclose(fp);
		buf[strcspn(buf, "\n")] = 0;
		// Lowering a live hard limit below its current usage can cause
		// synchronous reclaim or kill workers before reload can roll
		// back.
		bool extra = key == "pids.max" || key == "memory.swap.max";
		bool hard = key == "memory.max" || (only && extra);
		if (hard && specified && target != buf
			&& !safe_limit(dir, key, target, only != NULL))
			return false;
		if (key == "cpu.max.burst") {
			burst = target;
			old_burst = buf;
			continue;
		}
		if (key == "cpu.max" && !burst.empty()
			&& (target != buf || old_burst != burst)) {
			string credit = dir + "/cpu.max.burst";
			if (old_burst != "0")
				plan.push_back(Change(credit, old_burst, "0"));
			if (target != buf)
				plan.push_back(Change(path, buf, target));
			if (burst != "0")
				plan.push_back(Change(credit, "0", burst));
		} else if (target != buf) {
			plan.push_back(Change(path, buf, target));
		}
	}
	return true;
}

static bool apply_changes(const Changes &plan, bool *rollback_failed = NULL)
{
	for (size_t i = 0; i < plan.size(); ++i) {
		if (write_control(plan[i].path, plan[i].after))
			continue;
		while (i > 0) {
			--i;
			if (!write_control(plan[i].path, plan[i].before)
				&& rollback_failed)
				*rollback_failed = true;
		}
		return false;
	}
	return true;
}

struct Leaf {
	string conf, instance;
	std::vector<string> dirs;
	unsigned users;
	bool per_worker;
	Leaf() : users(0), per_worker(false) {}
};

static std::map<string, Leaf> leaves;
typedef std::map<int, ResourceTarget> Workers;
static Workers workers;

// Reserve a fresh identity even after a crash or PID reuse.
static bool create_worker(const ACL_MASTER_RESOURCE &r, string &dir)
{
	static unsigned sequence;
	for (;;) {
		char suffix[32];
		snprintf(suffix, sizeof(suffix), "/worker-%08x%08x",
			(unsigned)getpid(), ++sequence);
		dir = r.leaf + suffix;
		if (!mkdir(dir.c_str(), 0755))
			break;
		if (errno == EEXIST)
			continue;
		acl_msg_error(
			"cannot create %s: %s", dir.c_str(), strerror(errno));
		return false;
	}
	Changes plan;
	if (plan_changes(dir, r.worker_limits, plan) && apply_changes(plan))
		return true;
	rmdir(dir.c_str());
	return false;
}

bool master_resource_active(const string &path)
{
	return leaves.count(path) != 0;
}

string master_resource_instance()
{
	const char *root = acl_var_master_cgroup_root;
	struct statfs fs;
	const long cgroup2_magic = 0x63677270;
	if (*root != '/' || statfs(root, &fs) < 0
		|| fs.f_type != cgroup2_magic) {
		return "";
	}
	return string(root) + "/acl-master-" + path_id(acl_var_master_conf_dir);
}

string master_resource_service_id(const char *conf)
{
	return "service-" + path_id(conf);
}

static void remove_groups(const std::vector<string> &dirs)
{
	for (size_t i = dirs.size(); i > 0; --i) {
		if (rmdir(dirs[i - 1].c_str()) && errno != ENOENT)
			break;
	}
}

static void cleanup(const ACL_MASTER_RESOURCE &r)
{
	// rmdir never removes a populated cgroup, including surviving
	// descendants.
	if (!r.leaf.empty() && !leaves.count(r.leaf)) {
		if (rmdir(r.leaf.c_str()) < 0 && errno != ENOENT) {
			acl_msg_warn("resource: retaining %s: %s",
				r.leaf.c_str(), strerror(errno));
			master_resource_retired(r.leaf);
		}
	}
	remove_groups(r.dirs);
	if (!r.instance.empty())
		rmdir(r.instance.c_str());
}

static bool prepare(ACL_MASTER_RESOURCE &r, const char *conf,
	const string &name, const Settings &limits, bool moving = false)
{
	string instance = master_resource_instance();
	if (instance.empty()) {
		acl_msg_error("resource: %s is not a cgroup v2 mount",
			acl_var_master_cgroup_root);
		return false;
	}
	if (!master_resource_lock())
		return false;
	if (!make_dir(instance))
		return false;
	r.instance = instance;
	Settings service = limits;
	if (!(moving ? master_policy_compose(conf, service)
		     : master_policy_start(conf, service)))
		return false;
	Settings required = service;
	std::vector<Settings> policies;
	Settings child = r.worker_limits;
	if (r.worker_alerts.oom)
		child["memory.events"] = "";
	required.insert(child.begin(), child.end());
	if (!name.empty()) {
		const ResourceGroup &group = groups.find(name)->second;
		r.names = group.lineage;
		r.alerts.group_path = group.alerts.group_path;
	}
	// Every controller needed below must be available all the way down.
	if (r.alerts.oom)
		required["memory.events"] = "";
	for (size_t i = 0; i < r.names.size(); ++i) {
		const ResourceGroup &g = groups.find(r.names[i])->second;
		Settings policy = g.limits;
		if (!(moving ? master_policy_compose(r.names[i], policy)
			     : master_policy_start(r.names[i], policy)))
			return false;
		policies.push_back(policy);
		required.insert(policy.begin(), policy.end());
		if (g.alerts.oom)
			required["memory.events"] = "";
	}
	if (!enable(r.instance, required))
		return false;

	Changes plan;
	string dir = r.instance;
	for (size_t i = 0; i < r.names.size(); ++i) {
		dir += "/group-" + r.names[i];
		if (!make_dir(dir))
			return false;
		r.dirs.push_back(dir);
		// Starting another service must not undo a live group
		// adjustment.
		ResourceLimits *live = master_live_limits(dir);
		const Settings &policy =
			live && live->generation == config_generation
			? live->effective
			: policies[i];
		if (!enable(dir, required) || !plan_changes(dir, policy, plan))
			return false;
	}
	string path = dir + "/" + master_resource_service_id(conf);
	if (leaves.count(path) && leaves[path].conf != conf) {
		acl_msg_error("resource: conflicting service paths for %s",
			path.c_str());
		return false;
	}
	if (!make_dir(path))
		return false;
	r.leaf = path;
	if (leaves.count(path) && leaves[path].per_worker != r.per_worker()) {
		acl_msg_error(
			"stop %s before switching worker isolation", conf);
		return false;
	}
	if (r.per_worker()) {
		r.worker_alerts.group_path = r.alerts.group_path;
		// Validate the actual kernel files before committing any shared
		// quota.
		string probe;
		if (!enable(path, child) || !create_worker(r, probe)
			|| rmdir(probe.c_str()) < 0)
			return false;
	} else if (!leaves.count(path)) {
		// An empty service recovered after a crash may still delegate
		// controllers.
		FILE *fp =
			fopen((path + "/cgroup.subtree_control").c_str(), "r");
		if (!fp)
			return false;
		char token[64];
		string disable;
		while (fscanf(fp, "%63s", token) == 1)
			disable += string(" -") + token;
		fclose(fp);
		if (!disable.empty()
			&& !write_control(path + "/cgroup.subtree_control",
				disable.substr(1)))
			return false;
	}
	if (!plan_changes(r.leaf, service, plan) || !apply_changes(plan))
		return false;
	Leaf &leaf = leaves[r.leaf];
	leaf.conf = conf;
	leaf.per_worker = r.per_worker();
	leaf.dirs = r.dirs;
	leaf.instance = r.instance;
	++leaf.users;
	for (size_t i = 0; i < r.names.size(); ++i) {
		const ResourceGroup &g = groups.find(r.names[i])->second;
		ResourceLimits *live = master_live_limits(r.dirs[i]);
		bool fresh = !live || live->generation != config_generation;
		master_monitor_attach(
			r.dirs[i], g.alerts, g.limits, config_generation);
		if (fresh && moving)
			master_live_limits(r.dirs[i])->effective = policies[i];
		else if (fresh)
			master_policy_bound(r.names[i], r.dirs[i], policies[i]);
	}
	master_monitor_attach(r.leaf, r.alerts, limits, config_generation);
	if (moving)
		master_live_limits(r.leaf)->effective = service;
	else
		master_policy_bound(conf, r.leaf, service);
	acl_msg_info("resource: %s -> %s", conf, r.leaf.c_str());
	return true;
}
#endif

bool master_merge_limits(Settings &next, const Settings &patch)
{
	long long percent = 0, period = 100000;
	if (next.count("cpu.max")) {
		const string &cpu = next["cpu.max"];
		size_t space = cpu.find(' ');
		if (space != string::npos)
			period = atoll(cpu.c_str() + space + 1);
	}
	if (patch.count("cpu_period_us") && !patch.count("cpu_percent"))
		return false;
	for (Settings::const_iterator i = patch.begin(); i != patch.end();
		++i) {
		if (!quota_key(i->first)
			|| !parse_quota(i->first, i->second.c_str(), next,
				percent, period))
			return false;
	}
	return finish_quota(next, percent, period);
}

#ifdef __linux__
static bool plan_live(const string &dir, const Settings &next, Changes &plan)
{
	ResourceLimits *live = master_live_limits(dir);
	if (!live)
		return false;
	std::set<string> changed;
	const Settings &old = live->effective;
	for (Settings::const_iterator i = next.begin(); i != next.end(); ++i) {
		Settings::const_iterator prev = old.find(i->first);
		if (prev == old.end() || prev->second != i->second)
			changed.insert(i->first);
	}
	for (Settings::const_iterator i = old.begin(); i != old.end(); ++i)
		if (!next.count(i->first))
			changed.insert(i->first);
	if (changed.count("cpu.max") || changed.count("cpu.max.burst")) {
		changed.insert("cpu.max");
		changed.insert("cpu.max.burst");
	}
	return plan_changes(dir, next, plan, &changed);
}
#endif

// Apply a validated layer composition to one bound node.
int master_apply_limits(
	const ResourceTarget &t, ResourceSettings &next, const char *&msg)
{
#ifdef __linux__
	ResourceLimits *live = master_live_limits(t.path);
	if (!live) {
		msg = "target has no active cgroup";
		return 409;
	}
	Changes plan;
	if (!plan_live(t.path, next, plan)) {
		msg = "controller unavailable or hard "
		"limit below current usage";
		return 409;
	}
	bool rollback_failed = false;
	if (!apply_changes(plan, &rollback_failed)) {
		msg = rollback_failed
			? "rollback failed, inspect live cgroup limits"
			: "kernel rejected change, previous limits restored";
		return 500;
	}
	live->effective.swap(next);
	msg = "ok";
	return 200;
#else
	(void)t;
	(void)next;
	msg = "requires Linux cgroup v2";
	return 409;
#endif
}

static bool parse_oom_score_adj(ACL_XINETD_CFG_PARSER *cfg, string &score)
{
	const char *keys[] = { "master_oom_score_adj", "oom_score_adj" };
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
		const char *value = acl_xinetd_cfg_get(cfg, keys[i]);
		if (!value)
			continue;
		bool negative = *value == '-';
		if (negative || *value == '+')
			++value;
		long long magnitude;
		if (!score.empty()
			|| acl_array_size(acl_xinetd_cfg_get_ex(cfg, keys[i]))
				!= 1
			|| !number(value, 0, 1000, magnitude)) {
			return false;
		}
		score = decimal(negative ? -magnitude : magnitude);
	}
	return true;
}

#ifdef __linux__
static string base_settings(ACL_XINETD_CFG_PARSER *cfg)
{
	string result;
	for (int i = 0; i < acl_xinetd_cfg_size(cfg); ++i) {
		char *tag, *val;
		if (acl_xinetd_cfg_index(cfg, i, &tag, &val) < 0)
			continue;
		string k(tag);
		for (char &ch : k)
			ch = tolower((unsigned char)ch);
		if (online_key(k) && k != "master_resource_group")
			result += k + "=" + val + "\n";
	}
	return result;
}
#endif

bool master_resource_load(ACL_MASTER_SERV *serv, ACL_XINETD_CFG_PARSER *cfg)
{
	string name, affinity, score;
	Settings limits;
	int parent_signal = 0;
	const char *key = "master_parent_death_signal";
	const char *value = acl_xinetd_cfg_get(cfg, key);
	if (value) {
		if (!strcasecmp(value, "TERM"))
			parent_signal = SIGTERM;
		if (!strcasecmp(value, "KILL"))
			parent_signal = SIGKILL;
		if ((!parent_signal && strcasecmp(value, "none"))
			|| acl_array_size(acl_xinetd_cfg_get_ex(cfg, key))
				!= 1) {
			acl_msg_error("invalid or duplicate %s in %s", key,
				serv->conf);
			return false;
		}
	}
	if (!parse_oom_score_adj(cfg, score)) {
		acl_msg_error(
			"invalid or duplicate oom_score_adj "
			"in %s (expected -1000..1000)",
			serv->conf);
		return false;
	}
	ResourceAlerts alerts, worker;
	Settings worker_limits;
	if (!parse_limits(cfg, false, limits, name, affinity, alerts)
		|| !parse_limits(cfg, false, worker_limits, name, affinity,
			worker, NULL, true)) {
		acl_msg_error("invalid resource settings in %s", serv->conf);
		return false;
	}
	const char *scope = acl_xinetd_cfg_get(cfg, "master_resource_scope");
	if (scope && !strcasecmp(scope, "process")) {
		if (limits.empty() || !worker_limits.empty() || worker.oom
			|| !worker.address.empty()
			|| !worker.recipients.empty()) {
			acl_msg_error(
				"process scope requires master limits "
				"without master_worker_ overrides");
			return false;
		}
		worker_limits.swap(limits);
		worker = alerts;
		alerts = ResourceAlerts();
		alerts.group = name;
	}
	string base;
#ifdef __linux__
	base = base_settings(cfg);
#endif
	if (base.empty() && worker_limits.empty() && !worker.oom && !alerts.oom
		&& !parent_signal && name.empty() && affinity.empty()
		&& score.empty() && limits.empty()
		&& !master_policy_saved(serv->conf))
		return true;
	if (!name.empty()
		&& (invalid_groups.count(name) || !groups.count(name))) {
		acl_msg_error("unknown or invalid resource group %s for %s",
			name.c_str(), serv->conf);
		return false;
	}
#ifdef __linux__
	ACL_MASTER_RESOURCE *r = new ACL_MASTER_RESOURCE();
	alerts.conf = serv->conf;
	alerts.executable = serv->path;
	if (serv->version)
		alerts.version = serv->version;
	alerts.has_workers = !worker_limits.empty() || worker.oom;
	r->alerts = alerts;
	r->base_fields.swap(base);
	worker.conf = alerts.conf;
	worker.executable = alerts.executable;
	worker.version = alerts.version;
	if (worker.address.empty())
		worker.address = alerts.address;
	if (worker.recipients.empty())
		worker.recipients = alerts.recipients;
	r->worker_alerts = worker;
	r->worker_limits.swap(worker_limits);
	r->refs = 1;
	r->parent_signal = parent_signal;
	r->oom_score_adj.swap(score);
	r->pinned = !affinity.empty();
	if (r->pinned && !parse_affinity(affinity, r->cpus)) {
		acl_msg_error("invalid CPU affinity %s for %s",
			affinity.c_str(), serv->conf);
		delete r;
		return false;
	}
	r->name.swap(name);
	r->limits.swap(limits);
	serv->resource = r;
	return true;
#else
	acl_msg_error("resource limits for %s require Linux", serv->conf);
	return false;
#endif
}

// Do not modify live cgroups while merely parsing a candidate service.
bool master_resource_prepare(ACL_MASTER_SERV *serv)
{
#ifdef __linux__
	// The service may have moved groups or dropped all limits since the
	// crash.
	if (master_resource_blocked(serv->conf))
		return false;
	ACL_MASTER_RESOURCE *r = serv->resource;
	if (r
		&& (r->per_worker() || r->alerts.oom || !r->name.empty()
			|| !r->limits.empty()
			|| master_policy_saved(serv->conf))
		&& !prepare(*r, serv->conf, r->name, r->limits)) {
		acl_msg_error(
			"cannot prepare resource limits for %s", serv->conf);
		cleanup(*r);
		r->leaf.clear();
		r->dirs.clear();
		return false;
	}
#else
	(void)serv;
#endif
	return true;
}

bool master_worker_prepare(const ACL_MASTER_RESOURCE *r, string &dir)
{
#ifdef __linux__
	if (r && r->per_worker()) {
		if (!create_worker(*r, dir))
			return false;
		// Take the OOM baseline before the child can allocate memory.
		master_monitor_attach(dir, r->worker_alerts, r->worker_limits,
			config_generation);
	}
#else
	(void)r;
	(void)dir;
#endif
	return true;
}

void master_worker_started(
	const ACL_MASTER_RESOURCE *r, const string &dir, int pid)
{
#ifdef __linux__
	if (dir.empty())
		return;
	if (pid < 0) {
		master_monitor_detach(dir);
		rmdir(dir.c_str());
		return;
	}
	ResourceTarget &t = workers[pid];
	t.pid = pid;
	t.path = dir;
	t.group = r->name;
	t.group_path = r->alerts.group_path;
	t.conf = r->alerts.conf;
	t.score = r->oom_score_adj;
	t.workers = 1;
	master_monitor_set_pid(dir, pid);
#else
	(void)r;
	(void)dir;
	(void)pid;
#endif
}

void master_worker_exit(int pid)
{
#ifdef __linux__
	Workers::iterator it = workers.find(pid);
	if (it == workers.end())
		return;
	const string &dir = it->second.path;
	master_policy_end(master_policy_key(it->second));
	master_monitor_detach(dir);
	if (rmdir(dir.c_str()) < 0 && errno != ENOENT)
		master_resource_retired(dir);
	workers.erase(it);
#else
	(void)pid;
#endif
}

bool master_resource_join(const ACL_MASTER_RESOURCE *r, const string &worker)
{
#ifdef __linux__
	// Set the worker's score before migration and privilege drop. Lowering
	// it may require CAP_SYS_RESOURCE. Never change the parent's score.
	if (!r->oom_score_adj.empty()
		&& !write_control(
			"/proc/self/oom_score_adj", r->oom_score_adj)) {
		return false;
	}
	if (r->pinned && sched_setaffinity(0, sizeof(r->cpus), &r->cpus) < 0) {
		acl_msg_error("sched_setaffinity: %s", strerror(errno));
		return false;
	}
	// Writing 0 migrates only the calling worker, never the master.
	const string &dir = worker.empty() ? r->leaf : worker;
	return dir.empty() || write_control(dir + "/cgroup.procs", "0");
#else
	(void)worker;
	(void)r;
	return false;
#endif
}

bool master_resource_parent_check(const ACL_MASTER_RESOURCE *r)
{
#ifdef __linux__
	if (r->parent_signal) {
		// A respawn can inherit the master's SIGTERM handler before
		// exec.
		int sig = r->parent_signal;
		if ((sig == SIGTERM && signal(SIGTERM, SIG_DFL) == SIG_ERR)
			|| prctl(PR_SET_PDEATHSIG, sig, 0UL, 0UL, 0UL) < 0) {
			acl_msg_error("resource: parent death signal: %s",
				strerror(errno));
			return false;
		}
	}
	// A worker orphaned before migration might have missed the new master's
	// scan. Do not exec such a worker even when no death signal was
	// requested.
	if ((r->parent_signal || !r->leaf.empty())
		&& getppid() != acl_var_master_pid) {
		acl_msg_warn("resource: parent exited during worker startup");
		return false;
	}
#else
	(void)r;
#endif
	return true;
}

ACL_MASTER_RESOURCE *master_resource_retain(ACL_MASTER_RESOURCE *r)
{
	if (r)
		++r->refs;
	return r;
}

void master_resource_release(ACL_MASTER_RESOURCE *r)
{
	if (!r || --r->refs)
		return;
#ifdef __linux__
	for (size_t i = r->dirs.size(); i > 0; --i)
		master_monitor_detach(r->dirs[i - 1]);
	master_monitor_detach(r->leaf);
	if (!r->leaf.empty() && --leaves[r->leaf].users == 0) {
		leaves.erase(r->leaf);
		cleanup(*r);
	}
#endif
	delete r;
}

// On normal shutdown the event loop has already stopped. Without stop_wait
// there may be no more waitpid callbacks. Give workers a short grace period,
// never kill descendants or wait indefinitely for populated groups.
void master_resource_shutdown()
{
#ifdef __linux__
	for (int pass = 0; !leaves.empty() && pass < 26; ++pass) {
		if (pass)
			usleep(20000);
		for (Workers::iterator w = workers.begin(); w != workers.end();
			++w)
			rmdir(w->second.path.c_str());
		std::map<string, Leaf>::iterator it = leaves.begin();
		while (it != leaves.end()) {
			if (rmdir(it->first.c_str()) < 0 && errno != ENOENT) {
				++it;
				continue;
			}
			const Leaf &leaf = it->second;
			remove_groups(leaf.dirs);
			rmdir(leaf.instance.c_str());
			leaves.erase(it++);
		}
	}
#endif
}

void master_resource_targets(std::vector<ResourceTarget> &targets)
{
	typedef std::map<string, ResourceTarget> Index;
	Index by_group, by_service;
	for (std::map<string, ResourceGroup>::const_iterator it =
			groups.begin();
		it != groups.end(); ++it) {
		if (invalid_groups.count(it->first))
			continue;
		ResourceTarget &node = by_group[it->second.alerts.group_path];
		node.group = it->first;
		node.group_path = it->second.alerts.group_path;
	}
	std::set<string> bound;
	for (ACL_MASTER_SERV *s = acl_var_master_head; s; s = s->next) {
		ResourceTarget &item = by_service[s->conf];
		item.conf = s->conf;
		item.workers = s->total_proc;
		const ACL_MASTER_RESOURCE *r = s->resource;
		if (!r)
			continue;
		item.path = r->leaf;
		item.base_fields = r->base_fields;
		item.score = r->oom_score_adj;
		item.group = r->name;
		item.group_path = r->alerts.group_path;
		string prefix;
		for (size_t i = 0; i < r->dirs.size(); ++i) {
			if (i)
				prefix += "/";
			prefix += r->names[i];
			ResourceTarget &node = by_group[prefix];
			node.group = r->names[i];
			node.group_path = prefix;
			node.path = r->dirs[i];
			node.workers += item.workers;
			++node.services;
			if (i + 1 == r->dirs.size())
				++node.direct_services;
			bound.insert(node.group);
		}
	}
	for (Index::iterator i = by_group.begin(); i != by_group.end(); ++i) {
		if (i->second.path.empty() && bound.count(i->second.group))
			continue;
		targets.push_back(i->second);
	}
	for (Index::iterator i = by_service.begin(); i != by_service.end(); ++i)
		targets.push_back(i->second);
#if defined(__linux__)
	for (Workers::const_iterator w = workers.begin(); w != workers.end();
		++w)
		targets.push_back(w->second);
#endif
}

#ifdef __linux__
#include <sstream>
#include <fstream>
#include <memory>
namespace online
{
#include "master_group.inc"
#include "master_migrate.inc"
#include "master_batch.inc"
#include "master_config_live.inc"
} // namespace online
#endif

#ifdef __linux__
void master_migration_recover()
{
	if (!online::recover())
		acl_msg_fatal(
			"unresolved resource migration; check .resource-move");
}

int master_topology(const string &cmd, Settings &args, const string &source,
	const char *&msg, string &tx)
{
	if (online::blocked()) {
		msg = "unresolved migration; inspect journal and restart";
		return 503;
	}
	if (cmd == "resource_group_move" || cmd == "resource_service_batch")
		return online::batch(cmd, args, source, msg, tx);
	if (cmd == "resource_config_apply" || cmd == "resource_config_check")
		return online::update_config(cmd, args, source, msg, tx);
	bool check = cmd == "resource_migrate_check";
	bool move = check || cmd == "resource_service_move";
	string group = args["group"];
	if (!master_resource_valid_group(group)
		|| (move && !args.count("path")))
		return 400;
	string target = move ? args["path"] : group;
	if (target.empty() || target.size() > PATH_MAX)
		return 400;
	if (!check
		&& !master_topology_audit(
			cmd, target, source, group, 102, "pending")) {
		msg = "audit unavailable";
		return 503;
	}
	int status = move
		? online::migrate(args, group == "-" ? "" : group, check, msg)
		: online::change_group(cmd, group, args, msg);
	if (status == 200)
		msg = check ? "preflight passed" : "applied and saved";
	if (!check
		&& !master_topology_audit(
			cmd, target, source, group, status, msg))
		acl_msg_error("resource: failed to persist final audit for %s",
			target.c_str());
	return status;
}
#endif
