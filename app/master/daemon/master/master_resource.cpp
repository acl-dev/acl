#include "stdafx.h"
#include "master_params.h"
#include "master_resource.h"
#include "master_stats.h"
#include <dirent.h>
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
typedef std::map<string, string> Settings;

// Keep policy separate from the live binding. A future parent group can
// use the same policy, and a per-worker binding can descend from the leaf.
struct ResourceGroup {
	Settings limits;
	ResourceAlerts alerts;
};

struct ACL_MASTER_RESOURCE {
	unsigned refs;
	ResourceAlerts alerts;
	string name;
	string oom_score_adj; // Empty inherits the master's value; "0" resets it.
	int parent_signal;
	Settings limits;
	string instance, group, leaf;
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
		const char *unit = strchr(units, toupper((unsigned char) *end));
		if (!unit) {
			return false;
		}
		int shift = 10 * (1 + (int) (unit - units));
		if (n > (maxval >> shift)) {
			return false;
		}
		n <<= shift;
	}
	result = n;
	return true;
}

// Hundredths of one percent, without floating point or locale-dependent parsing.
static bool cpu_percent(const string &value, long long &result)
{
	size_t dot = value.find('.');
	long long whole, fraction = 0;
	if (!number(value.substr(0, dot).c_str(), 0, INT_MAX, whole)) return false;
	if (dot != string::npos) {
		string digits = value.substr(dot + 1);
		if (digits.size() > 2 || !number(digits.c_str(), 0, 99, fraction)) return false;
		if (digits.size() == 1) fraction *= 10;
	}
	result = whole * 100 + fraction;
	return result > 0;
}

bool master_resource_valid_group(const string &name)
{
	return !name.empty() && name.size() <= 128 && name[0] != '.'
		&& name.find_first_not_of("abcdefghijklmnopqrstuvwxyz"
			"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") == string::npos;
}

static bool parse_limits(ACL_XINETD_CFG_PARSER *cfg, bool group,
	Settings &out, string &name, string &affinity, ResourceAlerts &alerts)
{
	const char *prefix = group ? "resource_" : "master_";
	long long percent = 0, period = 100000, burst = 0;
	long long high = 0, maximum = LLONG_MAX;
	for (int i = 0; i < acl_xinetd_cfg_size(cfg); ++i) {
		char *key, *val;
		if (acl_xinetd_cfg_index(cfg, i, &key, &val) < 0 || !key || !val) {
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
			field[j] = (char) tolower((unsigned char) field[j]);
		}
		long long n;
		bool ok;
		if (field == (group ? "group" : "resource_group")) {
			name = val;
			ok = master_resource_valid_group(name);
		} else if (!group && field == "resource_scope") {
			ok = !strcasecmp(val, "service");
		} else if (!group && field == "cpu_affinity") {
			affinity = val;
			ok = !affinity.empty();
		} else if (field == "alert_cpu_percent" || field == "alert_memory_percent"
			|| field == "alert_tasks_percent") {
			ok = number(val, 0, 100, n);
			if (ok) {
				if (field == "alert_cpu_percent") alerts.cpu = (int) n;
				if (field == "alert_memory_percent") alerts.memory = (int) n;
				if (field == "alert_tasks_percent") alerts.tasks = (int) n;
			}
		} else if (field == "alert_oom") {
			ok = !strcasecmp(val, "yes") || !strcasecmp(val, "no");
			alerts.oom = !strcasecmp(val, "yes");
		} else if (field == "alert_notify_addr") {
			alerts.address = val;
			ok = !alerts.address.empty();
		} else if (field == "alert_notify_recipients") {
			alerts.recipients = val;
			ok = !alerts.recipients.empty();
		} else if (field == "cpu_percent") {
			ok = cpu_percent(val, percent);
		} else if (field == "cpu_period_us") {
			ok = number(val, 1000, 1000000, period);
			out["cpu.max"] = ""; // period requires an explicit percentage
		} else if (field == "cpu_burst_us") {
			ok = number(val, 0, LLONG_MAX, burst);
			out["cpu.max.burst"] = decimal(burst);
		} else if (field == "cpu_weight") {
			ok = number(val, 1, 10000, n);
			if (ok) out["cpu.weight"] = decimal(n);
		} else if (field == "tasks_max") {
			ok = number(val, 1, INT_MAX, n);
			if (ok) out["pids.max"] = decimal(n);
		} else if (field == "memory_oom_group") {
			ok = !strcasecmp(val, "yes") || !strcasecmp(val, "no");
			out["memory.oom.group"] = !strcasecmp(val, "yes") ? "1" : "0";
		} else if (field == "memory_max" || field == "memory_high"
			|| field == "memory_swap_max" || field == "memory_low"
			|| field == "memory_min") {
			ok = number(val, field == "memory_max" ? 1 : 0, LLONG_MAX, n, true);
			if (ok) {
				if (field == "memory_high") high = n;
				if (field == "memory_max") maximum = n;
				for (size_t j = 0; j < field.size(); ++j) {
					if (field[j] == '_') field[j] = '.';
				}
				out[field] = decimal(n);
			}
		} else if (group || field.compare(0, 9, "resource_") == 0) {
			ok = false;
		} else {
			continue; // Other master settings belong to the existing parser.
		}
		if (!ok || acl_array_size(acl_xinetd_cfg_get_ex(cfg, key)) != 1) {
			acl_msg_error("invalid or duplicate resource field %s=%s", key, val);
			return false;
		}
	}
	if (high > maximum || (!percent && (out.count("cpu.max")
		|| out.count("cpu.max.burst")))) {
		return false;
	}
	if (percent) {
		long long quota = percent * period / 10000;
		if (quota < 1000 || burst > quota) {
			return false;
		}
		out["cpu.max"] = decimal(quota) + " " + decimal(period);
	}
	if ((alerts.cpu && !out.count("cpu.max"))
		|| (alerts.memory && !out.count("memory.max"))
		|| (alerts.tasks && !out.count("pids.max"))) {
		acl_msg_error("resource alert requires a matching limit at the same level");
		return false;
	}
	alerts.is_group = group;
	alerts.group = name;
	return !group || !name.empty();
}

void master_resource_groups_load()
{
	groups.clear();
	invalid_groups.clear();
	const char *dir = acl_var_master_resource_dir;
	if (!*dir) {
		return;
	}
	DIR *dp = opendir(dir);
	if (!dp) {
		acl_msg_error("resource directory %s: %s", dir, strerror(errno));
		return;
	}
	struct dirent *de;
	while ((de = readdir(dp)) != NULL) {
		const char *ext = strrchr(de->d_name, '.');
		if (*de->d_name == '.' || !ext || (strcmp(ext, ".cf") && strcmp(ext, ".conf"))) {
			continue;
		}
		string path = string(dir) + "/" + de->d_name;
		struct stat st;
		ACL_XINETD_CFG_PARSER *cfg = lstat(path.c_str(), &st) == 0
			&& S_ISREG(st.st_mode) ? acl_xinetd_cfg_load(path.c_str()) : NULL;
		ResourceGroup group;
		string name, unused;
		if (!cfg || !parse_limits(cfg, true, group.limits, name, unused, group.alerts)
			|| groups.count(name)) {
			acl_msg_error("invalid or duplicate resource group in %s", path.c_str());
			const char *id = cfg ? acl_xinetd_cfg_get(cfg, "resource_group") : NULL;
			if (id) invalid_groups.insert(id);
		} else {
			group.alerts.conf = path;
			group.alerts.executable = "acl_master";
			groups[name] = group;
		}
		if (cfg) acl_xinetd_cfg_free(cfg);
	}
	closedir(dp);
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
		if (!number(range.substr(0, dash).c_str(), 0, CPU_SETSIZE - 1, first)) {
			return false;
		}
		last = first;
		if (dash != string::npos && !number(range.c_str() + dash + 1,
			first, CPU_SETSIZE - 1, last)) {
			return false;
		}
		for (int i = (int) first; i <= last; ++i) {
			if (!CPU_ISSET(i, &allowed) || CPU_ISSET(i, &cpus)) return false;
			CPU_SET(i, &cpus);
		}
		if (comma == string::npos) return true;
		pos = comma + 1;
	}
}

static string path_id(const char *path)
{
	char buf[32];
	snprintf(buf, sizeof(buf), "%016llx",
		(unsigned long long) acl_hash_crc64(path, strlen(path)));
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
		if (n == (ssize_t) value.size()) return true;
		errno = err;
	}
	acl_msg_error("resource: write %s = %s: %s",
		path.c_str(), value.c_str(), strerror(errno));
	return false;
}

static bool make_dir(const string &path)
{
	struct stat st;
	if (mkdir(path.c_str(), 0755) == 0) return true;
	if (errno == EEXIST && lstat(path.c_str(), &st) == 0
		&& S_ISDIR(st.st_mode) && st.st_uid == geteuid()
		&& !(st.st_mode & 0022)) {
		return true;
	}
	acl_msg_error("resource: cannot create or trust %s: %s",
		path.c_str(), strerror(errno));
	return false;
}

static string controllers(const Settings &limits)
{
	std::set<string> names;
	for (Settings::const_iterator it = limits.begin(); it != limits.end(); ++it) {
		names.insert(it->first.substr(0, it->first.find('.')));
	}
	string result;
	for (std::set<string>::iterator it = names.begin(); it != names.end(); ++it) {
		if (!result.empty()) result += " ";
		result += "+" + *it;
	}
	return result;
}

static bool enable(const string &dir, const Settings &limits)
{
	string control = dir + "/cgroup.subtree_control";
	if (!limits.empty() && !write_control(control, controllers(limits))) return false;
	// Optional accounting must never prevent a service from starting.
	if (acl_var_master_monitor_all) {
		FILE *fp = fopen((dir + "/cgroup.controllers").c_str(), "r");
		if (fp) {
			char token[64];
			while (fscanf(fp, "%63s", token) == 1) {
				string name(token);
				if (name == "cpu" || name == "memory" || name == "pids" || name == "io")
					write_control(control, "+" + name);
			}
			fclose(fp);
		}
	}
	return true;
}

// Restore removed limits on reload. Snapshot every target before the first
// write, including burst credit (the kernel checks it against the quota).
struct Change {
	string path, before, after;
	Change(const string &p, const string &b, const string &a)
	: path(p), before(b), after(a) {}
};

typedef std::vector<Change> Changes;

static bool plan_changes(const string &dir, const Settings &limits, Changes &plan)
{
	static const struct { const char *key, *initial; } files[] = {
		{"cpu.max.burst", "0"}, {"cpu.max", "max 100000"},
		{"cpu.weight", "100"}, {"pids.max", "max"},
		{"memory.oom.group", "0"}, {"memory.swap.max", "max"},
		{"memory.low", "0"}, {"memory.min", "0"},
		{"memory.high", "max"}, {"memory.max", "max"}
	};
	string burst, old_burst;
	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); ++i) {
		string key = files[i].key;
		string path = dir + "/" + key;
		Settings::const_iterator it = limits.find(files[i].key);
		bool specified = it != limits.end();
		string target = specified ? it->second : files[i].initial;
		FILE *fp = fopen(path.c_str(), "r");
		if (!fp && errno == ENOENT && (!specified ||
			(key == "cpu.max.burst" && target == "0"))) continue;
		char buf[128];
		if (!fp || !fgets(buf, sizeof(buf), fp)) {
			acl_msg_error("resource: read %s: %s", path.c_str(), strerror(errno));
			if (fp) fclose(fp);
			return false;
		}
		fclose(fp);
		buf[strcspn(buf, "\n")] = 0;
		// Lowering a live hard limit below its current usage can cause
		// synchronous reclaim or kill workers before reload can roll back.
		if (key == "memory.max" && specified && target != buf) {
			string current = dir + "/memory.current";
			FILE *usage = fopen(current.c_str(), "r");
			unsigned long long bytes;
			bool valid = usage && fscanf(usage, "%llu", &bytes) == 1;
			if (usage) fclose(usage);
			if (!valid || bytes > strtoull(target.c_str(), NULL, 10)) {
				acl_msg_error("resource: cannot safely set %s to %s; check %s",
					path.c_str(), target.c_str(), current.c_str());
				return false;
			}
		}
		if (key == "cpu.max.burst") {
			burst = target;
			old_burst = buf;
			continue;
		}
		if (key == "cpu.max" && !burst.empty() && (target != buf || old_burst != burst)) {
			string credit = dir + "/cpu.max.burst";
			if (old_burst != "0") plan.push_back(Change(credit, old_burst, "0"));
			if (target != buf) plan.push_back(Change(path, buf, target));
			if (burst != "0") plan.push_back(Change(credit, "0", burst));
		} else if (target != buf) {
			plan.push_back(Change(path, buf, target));
		}
	}
	return true;
}

static bool apply_changes(const Changes &plan)
{
	for (size_t i = 0; i < plan.size(); ++i) {
		if (write_control(plan[i].path, plan[i].after)) continue;
		while (i > 0) {
			--i;
			write_control(plan[i].path, plan[i].before);
		}
		return false;
	}
	return true;
}

struct Leaf {
	string conf, group, instance;
	unsigned users;
	Leaf() : users(0) {}
};

static std::map<string, Leaf> leaves;

bool master_resource_active(const string &path)
{
	return leaves.count(path) != 0;
}

string master_resource_instance()
{
	const char *root = acl_var_master_cgroup_root;
	struct statfs fs;
	const long cgroup2_magic = 0x63677270;
	if (*root != '/' || statfs(root, &fs) < 0 || fs.f_type != cgroup2_magic) {
		return "";
	}
	return string(root) + "/acl-master-" + path_id(acl_var_master_conf_dir);
}

string master_resource_service_id(const char *conf)
{
	return "service-" + path_id(conf);
}

static void cleanup(const ACL_MASTER_RESOURCE &r)
{
	// rmdir never removes a populated cgroup, including surviving descendants.
	if (!r.leaf.empty() && !leaves.count(r.leaf)) {
		if (rmdir(r.leaf.c_str()) < 0 && errno != ENOENT) {
			acl_msg_warn("resource: retaining %s: %s", r.leaf.c_str(), strerror(errno));
			master_resource_retired(r.leaf);
		}
	}
	if (!r.group.empty()) rmdir(r.group.c_str());
	if (!r.instance.empty()) rmdir(r.instance.c_str());
}

static bool prepare(ACL_MASTER_RESOURCE &r, const char *conf,
	const string &name, const Settings &limits)
{
	string instance = master_resource_instance();
	if (instance.empty()) {
		acl_msg_error("resource: %s is not a cgroup v2 mount", acl_var_master_cgroup_root);
		return false;
	}
	if (!master_resource_lock()) return false;
	if (!make_dir(instance)) return false;
	r.instance = instance;
	Settings required = limits;
	const Settings *parent = name.empty() ? NULL : &groups.find(name)->second.limits;
	if (parent) {
		required.insert(parent->begin(), parent->end());
	}
	if (r.alerts.oom || (parent && groups.find(name)->second.alerts.oom))
		required["memory.events"] = ""; // controller only, never a limit
	if (!enable(r.instance, required)) return false;

	Changes plan;
	if (parent) {
		string group = r.instance + "/group-" + name;
		if (!make_dir(group)) return false;
		r.group = group;
		if (!enable(r.group, required)
			|| !plan_changes(r.group, *parent, plan)) return false;
	}
	string path = (r.group.empty() ? r.instance : r.group) + "/" + master_resource_service_id(conf);
	if (leaves.count(path) && leaves[path].conf != conf) {
		acl_msg_error("resource: conflicting service paths for %s", path.c_str());
		return false;
	}
	if (!make_dir(path)) return false;
	r.leaf = path;
	if (!plan_changes(r.leaf, limits, plan)
		|| !apply_changes(plan)) return false;
	Leaf &leaf = leaves[r.leaf];
	leaf.conf = conf;
	leaf.group = r.group;
	leaf.instance = r.instance;
	++leaf.users;
	if (parent) master_monitor_attach(r.group, groups.find(name)->second.alerts);
	master_monitor_attach(r.leaf, r.alerts);
	acl_msg_info("resource: %s -> %s", conf, r.leaf.c_str());
	return true;
}
#endif

static bool parse_oom_score_adj(ACL_XINETD_CFG_PARSER *cfg, string &score)
{
	const char *keys[] = {"master_oom_score_adj", "oom_score_adj"};
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
		const char *value = acl_xinetd_cfg_get(cfg, keys[i]);
		if (!value) continue;
		bool negative = *value == '-';
		if (negative || *value == '+') ++value;
		long long magnitude;
		if (!score.empty() || acl_array_size(acl_xinetd_cfg_get_ex(cfg, keys[i])) != 1
			|| !number(value, 0, 1000, magnitude)) {
			return false;
		}
		score = decimal(negative ? -magnitude : magnitude);
	}
	return true;
}

bool master_resource_load(ACL_MASTER_SERV *serv, ACL_XINETD_CFG_PARSER *cfg)
{
	string name, affinity, score;
	Settings limits;
	int parent_signal = 0;
	const char *key = "master_parent_death_signal";
	const char *value = acl_xinetd_cfg_get(cfg, key);
	if (value) {
		if (!strcasecmp(value, "TERM")) parent_signal = SIGTERM;
		if (!strcasecmp(value, "KILL")) parent_signal = SIGKILL;
		if ((!parent_signal && strcasecmp(value, "none"))
			|| acl_array_size(acl_xinetd_cfg_get_ex(cfg, key)) != 1) {
			acl_msg_error("invalid or duplicate %s in %s", key, serv->conf);
			return false;
		}
	}
	if (!parse_oom_score_adj(cfg, score)) {
		acl_msg_error("invalid or duplicate oom_score_adj in %s (expected -1000..1000)",
			serv->conf);
		return false;
	}
	ResourceAlerts alerts;
	if (!parse_limits(cfg, false, limits, name, affinity, alerts)) {
		acl_msg_error("invalid resource settings in %s", serv->conf);
		return false;
	}
	if (!alerts.oom && !parent_signal && name.empty() && affinity.empty() && score.empty() && limits.empty()) return true;
	if (!name.empty() && (invalid_groups.count(name) || !groups.count(name))) {
		acl_msg_error("unknown or invalid resource group %s for %s",
			name.c_str(), serv->conf);
		return false;
	}
#ifdef __linux__
	ACL_MASTER_RESOURCE *r = new ACL_MASTER_RESOURCE;
	alerts.conf = serv->conf;
	alerts.executable = serv->path;
	if (serv->version) alerts.version = serv->version;
	r->alerts = alerts;
	r->refs = 1;
	r->parent_signal = parent_signal;
	r->oom_score_adj.swap(score);
	r->pinned = !affinity.empty();
	if (r->pinned && !parse_affinity(affinity, r->cpus)) {
		acl_msg_error("invalid CPU affinity %s for %s", affinity.c_str(), serv->conf);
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
	// The service may have moved groups or dropped all limits since the crash.
	if (master_resource_blocked(serv->conf)) return false;
	ACL_MASTER_RESOURCE *r = serv->resource;
	if (r && (r->alerts.oom || !r->name.empty() || !r->limits.empty())
		&& !prepare(*r, serv->conf, r->name, r->limits)) {
		acl_msg_error("cannot prepare resource limits for %s", serv->conf);
		cleanup(*r);
		r->leaf.clear();
		r->group.clear();
		return false;
	}
#else
	(void) serv;
#endif
	return true;
}

bool master_resource_join(const ACL_MASTER_RESOURCE *r)
{
#ifdef __linux__
	// Set the worker's score before migration and privilege drop. Lowering
	// it may require CAP_SYS_RESOURCE. Never change the parent's score.
	if (!r->oom_score_adj.empty()
		&& !write_control("/proc/self/oom_score_adj", r->oom_score_adj)) {
		return false;
	}
	if (r->pinned && sched_setaffinity(0, sizeof(r->cpus), &r->cpus) < 0) {
		acl_msg_error("sched_setaffinity: %s", strerror(errno));
		return false;
	}
	// Writing 0 migrates only the calling worker, never the master.
	return r->leaf.empty() || write_control(r->leaf + "/cgroup.procs", "0");
#else
	(void) r;
	return false;
#endif
}

bool master_resource_parent_check(const ACL_MASTER_RESOURCE *r)
{
#ifdef __linux__
	if (r->parent_signal) {
		// A respawn can inherit the master's SIGTERM handler before exec.
		if ((r->parent_signal == SIGTERM && signal(SIGTERM, SIG_DFL) == SIG_ERR)
			|| prctl(PR_SET_PDEATHSIG, r->parent_signal, 0UL, 0UL, 0UL) < 0) {
			acl_msg_error("resource: parent death signal: %s", strerror(errno));
			return false;
		}
	}
	// A worker orphaned before migration might have missed the new master's
	// scan. Do not exec such a worker even when no death signal was requested.
	if ((r->parent_signal || !r->leaf.empty()) && getppid() != acl_var_master_pid) {
		acl_msg_warn("resource: parent exited during worker startup");
		return false;
	}
#else
	(void) r;
#endif
	return true;
}

ACL_MASTER_RESOURCE *master_resource_retain(ACL_MASTER_RESOURCE *r)
{
	if (r) ++r->refs;
	return r;
}

void master_resource_release(ACL_MASTER_RESOURCE *r)
{
	if (!r || --r->refs) return;
#ifdef __linux__
	master_monitor_detach(r->group);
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
		if (pass) usleep(20000);
		std::map<string, Leaf>::iterator it = leaves.begin();
		while (it != leaves.end()) {
			if (rmdir(it->first.c_str()) < 0 && errno != ENOENT) {
				++it;
				continue;
			}
			const Leaf &leaf = it->second;
			if (!leaf.group.empty()) rmdir(leaf.group.c_str());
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
	for (std::map<string, ResourceGroup>::const_iterator it = groups.begin();
		it != groups.end(); ++it) {
		if (!invalid_groups.count(it->first)) by_group[it->first].group = it->first;
	}
	for (ACL_MASTER_SERV *s = acl_var_master_head; s; s = s->next) {
		ResourceTarget &item = by_service[s->conf];
		item.conf = s->conf;
		item.workers = s->total_proc;
		const ACL_MASTER_RESOURCE *r = s->resource;
		if (!r) continue;
		item.path = r->leaf;
		item.score = r->oom_score_adj;
		if (!r->name.empty()) {
			item.group = r->name;
			ResourceTarget &parent = by_group[r->name];
			parent.group = r->name;
			parent.path = r->group;
			parent.workers += item.workers;
			++parent.services;
		}
	}
	for (Index::iterator i = by_group.begin(); i != by_group.end(); ++i)
		targets.push_back(i->second);
	for (Index::iterator i = by_service.begin(); i != by_service.end(); ++i)
		targets.push_back(i->second);
}
