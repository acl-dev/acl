#include "stdafx.h"
#include "master.h"
#include "master_params.h"
#include "master_resource.h"
#include "master_stats.h"
#include <deque>
#include <sstream>
#include <time.h>
#ifdef __linux__
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#endif

using acl::json_node;
using std::string;
typedef ResourceSettings Limits;

string master_policy_key(const ResourceTarget &t)
{
	if (!t.pid)
		return t.conf.empty() ? t.group : t.conf;
	char buf[32];
	snprintf(buf, sizeof(buf), "pid:%d", t.pid);
	return buf;
}

#ifdef __linux__
namespace
{
// UTC survives master restarts. Within a run also track elapsed time so a
// backwards clock correction cannot indefinitely extend a lease or retry.
long long elapsed_ms()
{
	struct timespec ts;
	if (clock_gettime(CLOCK_BOOTTIME, &ts))
		return (long long)time(NULL) * 1000;
	return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

struct Policy {
	Limits permanent, temporary, timed;
	long long expires, deadline, retry;
	Policy() : expires(0), deadline(0), retry(0) {}
	bool durable() const { return !permanent.empty() || expires; }
	bool empty() const { return !durable() && temporary.empty(); }
	bool compose(Limits &out, bool startup = false) const
	{
		return master_merge_limits(out, permanent)
			&& (startup || master_merge_limits(out, temporary))
			&& master_merge_limits(out, timed);
	}
};

struct Audit {
	long long timestamp, expires;
	int status;
	string target, action, mode, source, reason, request, before, after,
		message, conf, transaction;
	void write(json_node &row) const
	{
		if (!transaction.empty())
			row.add_text("transaction", transaction.c_str());
		row.add_number("timestamp", timestamp)
			.add_number("status", status)
			.add_text("target", target.c_str())
			.add_text("action", action.c_str())
			.add_text("mode", mode.c_str())
			.add_text("source", source.c_str())
			.add_text("reason", reason.c_str())
			.add_text("request", request.c_str())
			.add_text("before", before.c_str())
			.add_text("after", after.c_str())
			.add_text("msg", message.c_str())
			.add_number("expires_at", expires)
			.add_text("conf", conf.c_str());
	}
};

typedef std::map<string, Policy> Policies;
Policies policies;
std::deque<Audit> history;
const size_t max_history = 256;
string file;
// A draining generation must not clear a newer binding after reparenting.
std::map<string, string> bindings;
bool healthy = true;
bool armed = false;

void timer(int, ACL_EVENT *, void *)
{
	armed = false;
	master_policy_tick();
}

void schedule()
{
	if (armed || !acl_var_master_global_event)
		return;
	for (Policies::const_iterator i = policies.begin(); i != policies.end();
		++i) {
		if (!i->second.expires)
			continue;
		acl_event_request_timer(
			acl_var_master_global_event, timer, NULL, 1000000, 0);
		armed = true;
		break;
	}
}

bool worker(const string &key)
{
	return key.compare(0, 4, "pid:") == 0;
}

string describe(const Limits &values)
{
	string text;
	for (Limits::const_iterator i = values.begin(); i != values.end();
		++i) {
		if (!text.empty())
			text += " ";
		text += i->first + "=" + i->second;
	}
	return text;
}

void write_policy(json_node &row, const string &key, const Policy &p, bool disk)
{
	row.add_text("target", key.c_str())
		.add_text("permanent", describe(p.permanent).c_str())
		.add_text("timed", describe(p.timed).c_str())
		.add_number("expires_at", p.expires);
	if (!disk)
		row.add_text("temporary", describe(p.temporary).c_str())
			.add_number("pending_restore", p.retry ? 1 : 0);
}

bool trusted(int fd)
{
	struct stat st;
	return !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_nlink == 1
		&& st.st_uid == geteuid() && !(st.st_mode & 0077);
}

int open_state()
{
	int fd = open(
		file.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
	if (fd >= 0 && !trusted(fd)) {
		close(fd);
		errno = EACCES;
		return -1;
	}
	return fd;
}

// One atomic rename publishes both durable overrides and their audit record.
bool save()
{
	if (!healthy)
		return false;
	int old = open_state();
	if (old < 0 && errno != ENOENT)
		return false;
	if (old >= 0)
		close(old);
	string tmp = file + ".tmp.XXXXXX";
	int fd = mkostemp(&tmp[0], O_CLOEXEC);
	if (fd < 0)
		return false;
	FILE *fp = fdopen(fd, "w");
	bool ok = fp && fchmod(fd, 0600) == 0
		&& fprintf(fp, "acl-resource-v1\n") > 0;
	for (Policies::const_iterator i = policies.begin();
		ok && i != policies.end(); ++i) {
		if (!i->second.durable() || worker(i->first))
			continue;
		acl::json json;
		write_policy(json.get_root(), i->first, i->second, true);
		ok = fprintf(fp, "%s\n", json.get_root().to_string().c_str())
			> 0;
	}
	for (size_t i = 0; ok && i < history.size(); ++i) {
		acl::json json;
		history[i].write(json.get_root());
		ok = fprintf(fp, "%s\n", json.get_root().to_string().c_str())
			> 0;
	}
	ok = ok && fprintf(fp, "end\n") > 0 && !fflush(fp) && !fsync(fd);
	if (fp) {
		if (fclose(fp))
			ok = false;
	} else
		close(fd);
	if (!ok || rename(tmp.c_str(), file.c_str())) {
		unlink(tmp.c_str());
		return false;
	}
	int dir = open(
		acl_var_master_queue_dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dir < 0 || fsync(dir))
		acl_msg_warn("resource policy directory sync failed");
	if (dir >= 0)
		close(dir);
	return true;
}

string field(json_node &r, const char *key)
{
	json_node *v = r[key];
	return v && v->get_text() ? v->get_text() : "";
}

bool decode_limits(const string &s, Limits &out)
{
	std::istringstream input(s);
	string pair;
	while (input >> pair) {
		size_t eq = pair.find('=');
		if (!eq || eq == string::npos)
			return false;
		string key = pair.substr(0, eq);
		if (!out.emplace(key, pair.substr(eq + 1)).second)
			return false;
	}
	return describe(out) == s;
}

bool restore(FILE *fp)
{
	char line[65536];
	if (!fgets(line, sizeof(line), fp) || strcmp(line, "acl-resource-v1\n"))
		return false;
	while (fgets(line, sizeof(line), fp)) {
		if (!strcmp(line, "end\n"))
			return fgetc(fp) == EOF && !ferror(fp);
		if (!strchr(line, '\n'))
			return false;
		acl::json json;
		json.update(line);
		if (!json.finish())
			return false;
		json_node &r = json.get_root();
		string key = field(r, "target");
		if (key.empty() || !r["expires_at"]
			|| !r["expires_at"]->get_int64())
			return false;
		long long expires = *r["expires_at"]->get_int64();
		if (!r["action"]) {
			if ((key[0] != '/' && !master_resource_valid_group(key))
				|| policies.count(key) || !r["permanent"]
				|| !r["timed"])
				return false;
			Policy &p = policies[key];
			p.expires = expires;
			if (expires > 253402300799LL)
				return false;
			if (expires) {
				long long ttl = expires - time(NULL);
				p.deadline = elapsed_ms() + ttl * 1000;
			}
			if (!decode_limits(field(r, "permanent"), p.permanent)
				|| !decode_limits(field(r, "timed"), p.timed)
				|| expires < 0
				|| (expires == 0) != p.timed.empty()
				|| p.empty())
				return false;
		} else {
			if (history.size() == max_history)
				return false;
			Audit a;
			a.timestamp = atoll(field(r, "timestamp").c_str());
			a.status = atoi(field(r, "status").c_str());
			a.target = key;
			a.expires = expires;
			a.action = field(r, "action");
			a.transaction = field(r, "transaction");
			a.mode = field(r, "mode");
			a.source = field(r, "source");
			a.reason = field(r, "reason");
			a.request = field(r, "request");
			a.before = field(r, "before");
			a.after = field(r, "after");
			a.message = field(r, "msg");
			a.conf = field(r, "conf");
			history.push_back(a);
		}
	}
	return false;
}

void put(const string &key, const Policy &policy)
{
	if (policy.empty())
		policies.erase(key);
	else
		policies[key] = policy;
}

int execute(const ResourceChange &c, bool expiry, const char *&msg)
{
	std::vector<ResourceTarget> targets;
	master_resource_targets(targets);
	const ResourceTarget *target = NULL;
	for (size_t i = 0; i < targets.size(); ++i) {
		if (master_policy_key(targets[i]) != c.key)
			continue;
		if (target) {
			msg = "ambiguous resource target";
			return 409;
		}
		target = &targets[i];
	}
	ResourceLimits *live = target ? master_live_limits(target->path) : NULL;
	Policy old;
	if (policies.count(c.key))
		old = policies[c.key];
	Policy next = old;
	Limits before, desired;
	if (live)
		before = live->effective;
	int status = 200;
	msg = "ok";
	if (!live && !(c.reset && !old.empty())) {
		status = target ? 409 : 404;
		msg = target ? "target has no active cgroup"
			     : "resource not found";
	} else if (c.reset) {
		if (c.mode == "all" || c.mode == "permanent")
			next.permanent.clear();
		if (c.mode == "all" || c.mode == "temporary")
			next.temporary.clear();
		if (c.mode == "all" || c.mode == "timed") {
			next.timed.clear();
			next.expires = next.deadline = next.retry = 0;
		}
	} else if (c.patch.count("cpu_period_us")
		&& !c.patch.count("cpu_percent")) {
		status = 400;
		msg = "cpu_period_us requires cpu_percent in the same request";
	} else if (worker(c.key) && c.mode == "permanent") {
		status = 400;
		msg = "a PID cannot identify a permanent worker";
	} else {
		Limits &layer = c.mode == "permanent"
			? next.permanent
			: c.mode == "timed" ? next.timed : next.temporary;
		for (Limits::const_iterator i = c.patch.begin();
			i != c.patch.end(); ++i)
			layer[i->first] = i->second;
		if (c.ttl) {
			next.expires = time(NULL) + c.ttl;
			next.deadline = elapsed_ms() + c.ttl * 1000;
			next.retry = 0;
		}
	}
	if (status == 200 && live) {
		// Check both compositions: temporary changes disappear on
		// restart.
		desired = live->configured;
		Limits durable = desired;
		if (!next.compose(desired) || !next.compose(durable, true)) {
			status = 400;
			msg = "invalid or inconsistent resource limits";
		} else
			status = master_apply_limits(*target, desired, msg);
	}
	if (status == 200)
		put(c.key, next);
	Audit a;
	a.timestamp = time(NULL);
	a.expires = expiry || c.reset ? old.expires : next.expires;
	a.status = status;
	a.target = c.key;
	a.conf = target ? target->conf : "";
	a.action = expiry ? "expire" : c.reset ? "reset" : "set";
	a.mode = c.mode;
	a.source = c.source;
	a.reason = c.reason;
	a.request = describe(c.patch);
	a.before = describe(before);
	a.after = live ? describe(live->effective) : "";
	a.message = msg;
	history.push_back(a);
	if (history.size() > max_history)
		history.pop_front();
	if (!save()) {
		if (status == 200) {
			put(c.key, old);
			const char *err = NULL;
			int result = live
				? master_apply_limits(*target, before, err)
				: 200;
			bool ok = result == 200;
			msg = ok
				? "cannot commit policy and "
				"audit, change reverted"
				: "cannot commit policy, rollback "
				"failed, inspect cgroup";
			status = 500;
			history.back().status = status;
			history.back().message = msg;
			history.back().after =
				live ? describe(live->effective) : "";
		}
		acl_msg_error("resource policy storage failed for %s: %s",
			c.key.c_str(), msg);
	}
	return status;
}
} // namespace
#endif

void master_policy_init()
{
#ifdef __linux__
	if (!file.empty())
		return;
	file = string(acl_var_master_queue_dir) + "/resource-policy.state";
	int fd = open_state();
	if (fd < 0)
		healthy = errno == ENOENT;
	else {
		FILE *fp = fdopen(fd, "r");
		healthy = fp && restore(fp);
		if (fp)
			fclose(fp);
		else
			close(fd);
	}
	if (!healthy) {
		policies.clear();
		history.clear();
		acl_msg_error(
			"cannot trust resource-policy.state, using "
			"configuration only, changes disabled");
	}
	master_policy_tick();
#endif
}

void master_policy_rejected(const ResourceChange &c, const char *msg)
{
#ifdef __linux__
	if (!healthy)
		return;
	Audit a;
	a.timestamp = time(NULL);
	a.expires = 0;
	a.status = 400;
	a.target = c.key.empty() ? "(invalid)" : c.key;
	a.action = c.reset ? "reset" : "set";
	a.mode = c.mode.substr(0, 16);
	a.source = c.source;
	a.reason = c.reason.substr(0, 256);
	a.request = describe(c.patch);
	a.message = msg;
	history.push_back(a);
	if (history.size() > max_history)
		history.pop_front();
	if (!save())
		acl_msg_error("cannot save rejected resource adjustment");
#else
	(void)c;
	(void)msg;
#endif
}

bool master_policy_saved(const string &key)
{
#ifdef __linux__
	return policies.count(key) && policies[key].durable();
#else
	(void)key;
	return false;
#endif
}

bool master_policy_start(const string &key, Limits &limits)
{
#ifdef __linux__
	Policies::iterator it = policies.find(key);
	if (it == policies.end())
		return true;
	if (it->second.compose(limits, true))
		return true;
	acl_msg_error("invalid saved resource policy for %s", key.c_str());
	return false;
#else
	(void)key;
	(void)limits;
	return true;
#endif
}

void master_policy_bound(
	const string &key, const string &path, const Limits &effective)
{
#ifdef __linux__
	ResourceLimits *live = master_live_limits(path);
	if (live)
		live->effective = effective;
	master_policy_end(key, "");
	if (live)
		bindings[key] = path;
#else
	(void)key;
	(void)path;
	(void)effective;
#endif
}

void master_policy_end(const string &key, const string &path)
{
#ifdef __linux__
	if (!path.empty() && bindings.count(key) && bindings[key] != path)
		return;
	bindings.erase(key);
	Policies::iterator i = policies.find(key);
	if (i == policies.end())
		return;
	if (worker(key))
		policies.erase(i);
	else {
		i->second.temporary.clear();
		if (i->second.empty())
			policies.erase(i);
	}
#else
	(void)key;
	(void)path;
#endif
}

int master_policy_change(const ResourceChange &c, const char *&msg)
{
#ifdef __linux__
	if (!healthy) {
		msg = "policy storage unavailable";
		return 500;
	}
	int status = execute(c, false, msg);
	if (c.ttl)
		schedule();
	return status;
#else
	(void)c;
	msg = "requires Linux cgroup v2";
	return 409;
#endif
}

void master_policy_tick()
{
#ifdef __linux__
	long long now = time(NULL), elapsed = elapsed_ms();
	for (Policies::iterator i = policies.begin(); i != policies.end();) {
		Policies::iterator current = i++;
		const Policy &p = current->second;
		bool waiting = p.retry
			? p.retry > elapsed
			: (p.expires > now && p.deadline > elapsed);
		if (!p.expires || waiting)
			continue;
		ResourceChange c;
		c.key = current->first;
		c.mode = "timed";
		c.source = "timer";
		c.reset = true;
		const char *msg = NULL;
		if (execute(c, true, msg) != 200) {
			policies[c.key].retry = elapsed + 5000;
			acl_msg_warn("resource restore pending for %s: %s",
				c.key.c_str(), msg);
		}
	}
	schedule();
#endif
}

void master_policy_info(const ResourceTarget &target, json_node &row)
{
#ifdef __linux__
	Policies::const_iterator i = policies.find(master_policy_key(target));
	if (i == policies.end())
		return;
	const Policy &p = i->second;
	row.add_text("override_mode",
		p.expires ? "timed"
			  : !p.temporary.empty() ? "temporary" : "permanent");
	if (p.expires)
		row.add_number("expires_at", p.expires);
	if (p.retry)
		row.add_number("pending_restore", 1);
#else
	(void)target;
	(void)row;
#endif
}

void master_policy_query(
	bool audit, const string &key, acl::json &json, json_node &rows)
{
#ifdef __linux__
	if (audit) {
		for (size_t n = history.size(); n > 0; --n) {
			const Audit &a = history[n - 1];
			if (!key.empty() && a.target != key
				&& "tx:" + a.transaction != key)
				continue;
			json_node &row = json.create_node();
			a.write(row);
			rows.add_child(row);
		}
	} else {
		for (Policies::const_iterator i = policies.begin();
			i != policies.end(); ++i) {
			if (!key.empty() && i->first != key)
				continue;
			json_node &row = json.create_node();
			write_policy(row, i->first, i->second, false);
			rows.add_child(row);
		}
	}
#else
	(void)audit;
	(void)key;
	(void)json;
	(void)rows;
#endif
}

#ifdef __linux__
// Moving a binding must preserve temporary overrides and lease deadlines.
bool master_policy_compose(const string &key, Limits &limits)
{
	return healthy
		&& (!policies.count(key) || policies.at(key).compose(limits));
}

void master_policy_move(const string &key, const string &path)
{
	bindings[key] = path;
}

bool master_topology_audit(const string &cmd, const string &target,
	const string &source, const string &request, int status,
	const string &msg, const string &tx, const string &before,
	const string &after)
{
	Audit a;
	a.timestamp = time(NULL);
	a.expires = 0;
	a.transaction = tx;
	a.before = before;
	a.after = after;
	a.action = cmd;
	a.target = target;
	a.mode = "permanent";
	a.source = source;
	a.request = request;
	a.status = status;
	a.message = msg;
	history.push_back(a);
	if (history.size() > max_history)
		history.pop_front();
	return save();
}
#endif
