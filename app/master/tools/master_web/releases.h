// The coordinator stores the reviewed inputs and rollback images separately
// from the rolling backup history. Only one wave may mutate this instance.
namespace releases
{
const char* const commands =
	"release_create,release_list,release_detail,release_approve,"
	"release_reject,"
	"release_run,release_promote,release_cancel,release_recover";

struct Item {
	string node, id, revision, content, original, binding, applied,
		state = "waiting", detail, spec;
	void render_content(json_node& row) const
	{
		row.add_text("revision", revision.c_str())
			.add_text("binding", binding.c_str())
			.add_text("applied", applied.c_str())
			.add_text("content", content.c_str())
			.add_text("original", original.c_str());
	}
};
struct Plan {
	string id, author, reviewer, reason, decision, state, executor;
	string action, failure;
	long long batch = 0, observe = 0, interval = 0;
	bool options(json_node& in)
	{
		action = field(in, "on_failure");
		if (action.empty())
			return !in["batch"] && !in["observe"] &&
				!in["interval"] && !in["on_failure"];
		return contains("pause,rollback", action) &&
			admin::Parameters::integer(
				field(in, "batch"), 1, 32, batch) &&
			admin::Parameters::integer(
				field(in, "observe"), 1, 300, observe) &&
			admin::Parameters::integer(
				field(in, "interval"), 0, 300, interval);
	}
	long long created = 0, updated = 0, canary = 0;
	std::vector<Item> items;

	string path() const
	{
		return admin::releases_dir() + "/" + id;
	}
	void render(acl::json& out, json_node& obj, bool full) const
	{
		obj.add_text("id", id.c_str())
			.add_text("author", author.c_str())
			.add_text("reviewer", reviewer.c_str())
			.add_text("reason", reason.c_str())
			.add_text("decision", decision.c_str())
			.add_text("executor", executor.c_str())
			.add_text("state", state.c_str())
			.add_number("canary", canary)
			.add_number("created", created)
			.add_number("updated", updated);
		if (batch)
			obj.add_number("batch", batch)
				.add_number("observe", observe)
				.add_number("interval", interval)
				.add_text("on_failure", action.c_str())
				.add_text("health_failure", failure.c_str());
		json_node& list = out.create_array();
		for (const Item& it : items) {
			json_node& row = out.create_node();
			row.add_text("node", it.node.c_str())
				.add_text("id", it.id.c_str())
				.add_text("state", it.state.c_str())
				.add_text("detail", it.detail.c_str());
			if (batch)
				row.add_text(
				"health_policy", it.spec.c_str());
			if (full)
				it.render_content(row);
			list.add_child(row);
		}
		obj.add_child("targets", list);
	}
	bool save()
	{
		updated = time(NULL);
		acl::json out;
		render(out, out.get_root(), true);
		return admin::durable(
			path(), out.get_root().to_string().c_str());
	}
	bool read(const string& key)
	{
		if (!admin::version_id(key))
			return false;
		id = key;
		acl::json doc;
		if (!admin::read_record(path(), doc))
			return false;
		json_node& r = doc.get_root();
		if (field(r, "id") != key || !r["targets"])
			return false;
		if (!options(r))
			return false;
		failure = field(r, "health_failure");
		author = field(r, "author");
		reviewer = field(r, "reviewer");
		executor = field(r, "executor");
		reason = field(r, "reason");
		decision = field(r, "decision");
		state = field(r, "state");
		created = atoll(field(r, "created").c_str());
		updated = atoll(field(r, "updated").c_str());
		canary = atoll(field(r, "canary").c_str());
		json_node* list = r["targets"]->get_obj();
		if (!list || !list->is_array())
			return false;
		for (json_node* v = list->first_child(); v;
			v = list->next_child()) {
			Item it;
			it.node = field(*v, "node");
			it.id = field(*v, "id");
			it.revision = field(*v, "revision");
			it.content = field(*v, "content");
			it.original = field(*v, "original");
			it.binding = field(*v, "binding");
			it.spec = field(*v, "health_policy");
			it.applied = field(*v, "applied");
			it.state = field(*v, "state");
			it.detail = field(*v, "detail");
			if (!name_ok(it.node) || !name_ok(it.id) ||
				it.original.empty() || it.content.empty())
				return false;
			items.push_back(it);
		}
		return !items.empty() && canary >= 0 &&
			(size_t)canary < items.size();
	}
};

bool directory(Names& ids)
{
	DIR* dir = opendir(admin::releases_dir().c_str());
	if (!dir)
		return false;
	while (struct dirent* e = readdir(dir))
		if (admin::version_id(e->d_name))
			ids.insert(e->d_name);
	closedir(dir);
	return true;
}

#include "lifecycle.h"

bool admin_user(const Account& u)
{
	return u.nodes == "*" && u.groups == "*" && role(u, "admin");
}

// Send only server-built requests. The target still enforces its own policy.
int invoke(const Access& a, Item& it, const string& cmd, acl::json& result,
	bool undo = false, const string& plan = "")
{
	admin::Deployment policy;
	if (!a.nodes.count(it.node) || !policy.load_policy(it.node))
		return 503;
	bool local = policy.endpoint.empty();
	string binding = a.nodes.at(it.node) + "\n" + policy.endpoint + "\n" +
		policy.remote;
	if (local) {
		Strings paths;
		if (admin::config_map(a, it.node, paths, policy) != 200 ||
			!paths.count(it.id) ||
			(!policy.handlers.count(it.id) &&
				!policy.services.count(it.id)))
			return 403;
		binding += "\n" + paths.at(it.id) + "\n" +
			(policy.handlers.count(it.id)
				? policy.handlers.at(it.id)
				: "");
	}
	if (it.binding.empty())
		it.binding = binding;
	if (it.binding != binding)
		return 409;
	Call c;
	c.node = it.node;
	c.cmd = cmd;
	c.path = it.id;
	c.reason = plan;
	acl::json request;
	json_node& in = request.get_root();
	in.add_text("id", it.id.c_str());
	if (cmd == "config_health")
		in.add_text("revision", it.applied.c_str());
	else if (cmd != "config_read")
		in.add_text("revision",
			  (undo ? it.applied : it.revision).c_str())
			.add_text("content",
				(undo ? it.original : it.content).c_str());
	bool publish = cmd == "config_publish";
	if (publish && !audit(a.user, c, "release", 102))
		return 500;
	int code;
	string msg;
	if (local) {
		code = admin::configs(a, c, in, result, policy, msg);
	} else {
		acl::string wire;
		code = admin::proxy(policy, c, in, wire);
		if (code != 502) {
			result.update(wire.c_str());
			if (!result.finish())
				code = 502;
			else
				msg = field(result.get_root(), "msg");
		}
	}
	if (publish)
		audit(a.user, c, "release", code);
	if (code != 200 || publish)
		it.detail =
			msg.empty() ? "状态码 " + std::to_string(code) : msg;
	return code;
}

int check(const Access& a, Item& it, bool initial, bool& review,
	bool automatic = false)
{
	admin::Deployment policy;
	if (!policy.load_policy(it.node))
		return 500;
	if (policy.review.count(it.id))
		review = true;
	acl::json doc;
	int code = invoke(a, it, "config_read", doc);
	if (code != 200)
		return code;
	json_node& r = doc.get_root();
	if (initial)
		it.spec = field(r, "health_policy");
	else if (!it.spec.empty() && it.spec != field(r, "health_policy"))
		return 409;
	if (field(r, "revision") != it.revision)
		return 409;
	if (field(r, "publish") != "1" && field(r, "publish") != "2")
		return 403;
	if (automatic && field(r, "publish") == "2") {
		admin::Probe probe;
		if (!probe.parse(it.spec) || probe.address.empty()) {
			it.detail = "自定义发布须配置业务探测";
			return 409;
		}
	}
	if (field(r, "release_protocol") != "1") {
		it.detail = "目标节点需要升级至支持发布单的版本";
		return 409;
	}
	if (!policy.endpoint.empty() && field(r, "approval") == "1") {
		it.detail = "请直接在要求审批的目标节点创建发布单";
		return 403;
	}
	string before = field(r, "content");
	if (initial)
		it.original = before;
	if (it.original != before || before.empty() || it.content == before)
		return 409;
	acl::json validation;
	return invoke(a, it, "config_validate", validation);
}

bool rollback(Plan& p, const Access& a)
{
	p.state = "reverting";
	if (!p.save())
		return false;
	bool ok = true;
	for (auto iter = p.items.rbegin(); iter != p.items.rend(); ++iter) {
		Item& it = *iter;
		if (!contains("done,applying,reverting,uncertain", it.state))
			continue;
		string current, rev, last;
		int code = 503;
		// The peer can still be activating when the coordinator
		// restarts.
		for (int retry = 0; retry <= 42; retry++) {
			acl::json doc;
			code = invoke(a, it, "config_read", doc);
			if (code == 200) {
				current = field(doc.get_root(), "content");
				rev = field(doc.get_root(), "revision");
				last = field(doc.get_root(), "last_release");
			}
			if (code != 503 || admin::has_pending())
				break;
			acl::fiber::delay(500);
		}
		if (it.applied.empty() && last == p.id &&
			current == it.content)
			it.applied = rev;
		if (code == 200 && current == it.original &&
			!admin::has_pending()) {
			it.state = "restored";
		} else if (code == 200 && current == it.content &&
			!it.applied.empty() && rev == it.applied) {
			it.state = "reverting";
			if (!p.save())
				return false;
			acl::json result;
			it.state = invoke(a, it, "config_publish", result,
				true, p.id) == 200
				? "restored"
				: "uncertain";
		} else {
			it.state = "uncertain";
			it.detail = "无法确认当前版本归属，未覆盖文件，"
				"请人工核对";
		}
		if (it.state == "uncertain")
			ok = false;
		if (!p.save())
			return false;
	}
	p.state = ok ? "rolled_back" : "attention";
	return p.save() && ok;
}

bool eligible(const Plan& p, const string& reviewer)
{
	if (reviewer == p.author)
		return false;
	for (const auto& it : p.items) {
		admin::Deployment policy;
		if (!policy.load_policy(it.node))
			return false;
		if (policy.review.count(it.id) && reviewer.empty())
			return false;
		if (policy.reviewers.count(it.id) &&
			!contains(policy.reviewers.at(it.id), reviewer))
			return false;
	}
	return true;
}

#include "rollout.h"

bool wave(Plan& p, Access& a, size_t end)
{
	bool review = false;
	for (Item& it : p.items) {
		bool valid;
		if (it.state == "done") {
			acl::json doc;
			valid = invoke(a, it, "config_read", doc) == 200 &&
				field(doc.get_root(), "revision") ==
				it.applied;
		} else
			valid = check(a, it, false, review) == 200;
		if (!valid || (review && p.reviewer.empty())) {
			if (it.state != "done")
				it.state = "failed";
			if (it.detail.empty())
				it.detail = "版本、权限或发布策略已变化";
			rollback(p, a);
			return false;
		}
	}
	for (size_t i = 0; i < end; i++) {
		Item& it = p.items[i];
		if (it.state == "done")
			continue;
		it.state = "applying";
		if (!p.save())
			return false;
		acl::json result;
		int code =
			invoke(a, it, "config_publish", result, false, p.id);
		if (code == 200) {
			it.applied =
				field(result.get_root(), "applied_revision");
			if (it.applied.empty())
				code = 502;
		}
		if (code != 200) {
			it.state = (code >= 500) ? "uncertain"
				: code == 424	 ? "restored"
				: "failed";
			if (it.detail.empty())
				it.detail =
				"发布失败 " + std::to_string(code);
			rollback(p, a);
			return false;
		}
		it.state = "done";
		if (!p.save())
			return false;
	}
	return true;
}

void execute(Plan& p, Access& a, bool cancel)
{
	if (cancel) {
		rollback(p, a);
		return;
	}
	size_t done = 0;
	while (done < p.items.size() && p.items[done].state == "done")
		done++;
	std::vector<Baseline> samples(p.items.size());
	if (p.batch && done && !observe(p, a, samples, done < p.items.size()))
		return;
	while (done < p.items.size()) {
		if (!eligible(p, p.reviewer)) {
			rollback(p, a);
			return;
		}
		size_t end = !done && p.canary
			? (size_t)p.canary
			: (p.batch ? std::min(done + (size_t)p.batch,
				p.items.size())
				: p.items.size());
		p.state = "running";
		if (!wave(p, a, end))
			return;
		done = end;
		if (!p.batch)
			break;
		if (!observe(p, a, samples, done < p.items.size()))
			return;
	}
	p.state = done == p.items.size() ? "completed" : "observing";
	p.save();
}

struct Work {
	Access access;
	Plan plan;
	int lock;
	bool cancel;
};
void worker(ACL_FIBER*, void* arg)
{
	Work* w = static_cast<Work*>(arg);
	admin::Descriptor held(w->lock);
	execute(w->plan, w->access, w->cancel);
	Plan saved;
	if (saved.read(w->plan.id) && saved.state == w->plan.state &&
		!contains("running,reverting", saved.state))
		publish_event(saved);
	else
		w->plan.state = "attention";
	Call c;
	c.node = w->plan.items.front().node;
	c.path = w->plan.id;
	c.cmd = "release_result";
	c.reason = w->plan.state;
	audit(w->access.user, c, "release",
		contains("completed,observing", c.reason) ? 200 : 409);
	delete w;
}

bool recover()
{
	Access a;
	if (!load(a, "") || !admin::recover_target(a))
		return false;
	Names ids;
	if (!directory(ids))
		return false;
	bool ok = true;
	for (const string& id : ids) {
		Plan p;
		if (!p.read(id)) {
			ok = false;
			continue;
		}
		if (!contains("running,reverting,attention", p.state))
			continue;
		a.user.name = p.executor;
		bool restored = rollback(p, a);
		if (restored || p.state == "attention")
			publish_event(p);
		Call c;
		c.node = p.items.front().node;
		c.path = id;
		c.cmd = "release_recover";
		c.reason = p.state;
		audit(a.user, c, "recovery", restored ? 200 : 503);
		if (!restored)
			ok = false;
	}
	return ok;
}

void startup(ACL_FIBER*, void*)
{
	if (access(admin::releases_dir().c_str(), F_OK))
		return;
	admin::Descriptor lock(open((filename() + ".lock").c_str(),
		O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600));
	if (trusted(lock.fd) && !flock(lock.fd, LOCK_EX | LOCK_NB) &&
		!recover())
		logger_error("release recovery requires operator attention");
}

int create_plan(const Access& a, json_node& input, Plan& p, string& message)
{
	auto fail = [&](int code, const string& why) {
		message = why;
		return code;
	};
	p.author = a.user.name;
	p.created = time(NULL);
	p.reason = field(input, "reason");
	json_node* targets =
		input["targets"] ? input["targets"]->get_obj() : NULL;
	string count = field(input, "canary");
	if (!targets || !targets->is_array() || p.reason.empty() ||
		p.reason.size() > 256 ||
		(!count.empty() &&
			!admin::Parameters::integer(count, 0, 31, p.canary)))
		return fail(400, "请填写原因、目标和有效的灰度数量");
	if (!p.options(input))
		return fail(400, "自动发布参数无效");
	bool needed = field(input, "review") == "1";
	Names unique;
	for (json_node* v = targets->first_child(); v;
		v = targets->next_child()) {
		Item it;
		it.node = field(*v, "node");
		it.id = field(*v, "id");
		it.revision = field(*v, "revision");
		it.content = field(*v, "content");
		if (!name_ok(it.node) || !name_ok(it.id) ||
			it.content.empty() ||
			it.content.size() > admin::max_size ||
			it.revision.empty() || p.items.size() >= 32 ||
			!unique.insert(it.node + "/" + it.id).second)
			return fail(400, "目标重复、参数无效或超过 32 项");
		int status = check(a, it, true, needed, p.batch != 0);
		if (status != 200) {
			if (it.detail.empty())
				it.detail = "请检查版本和发布策略";
			string label = it.node + "/" + it.id + " ";
			return fail(status, label + it.detail);
		}
		if (p.batch) {
			admin::Probe probe;
			if (!probe.parse(it.spec))
				return fail(
				409, "目标节点尚不支持自动健康检查");
		}
		if (!p.batch)
			it.spec.clear();
		p.items.push_back(it);
	}
	if (p.items.empty() || (size_t)p.canary >= p.items.size() ||
		p.id.empty())
		return fail(400, "首批数量必须小于目标总数");
	p.state = needed ? "pending" : "ready";
	return 200;
}
int launch(const Access& a, const string& cmd, const Plan& p, int fd,
	string& message)
{
	auto fail = [&](int code, const string& why) {
		message = why;
		return code;
	};
	bool cancel = cmd == "release_cancel";
	if (!((cmd == "release_run" && p.state == "ready") ||
		    ((cmd == "release_promote" || cancel) &&
			    contains("observing,paused", p.state))))
		return fail(409, "发布状态已变化，请刷新");
	if (!cancel && !eligible(p, p.reviewer))
		return fail(409, "审批策略已变化，请重新提交");
	Work* job = new Work;
	job->access = a;
	job->plan = p;
	job->cancel = cancel;
	job->lock = dup(fd);
	job->plan.executor = a.user.name;
	job->plan.state = cancel ? "reverting" : "running";
	if (job->lock < 0 || fcntl(job->lock, F_SETFD, FD_CLOEXEC) < 0 ||
		!job->plan.save() ||
		!acl_fiber_create(worker, job, 512 * 1024)) {
		if (job->lock >= 0)
			close(job->lock);
		delete job;
		return fail(500, "启动失败，请执行恢复检查");
	}

	return 200;
}
bool handle(HttpRequest& req, HttpResponse& res, json_node& input,
	const string& token)
{
	string cmd = field(input, "cmd"), id = field(input, "id"),
	       node = field(input, "node");
	bool read = cmd == "release_list" || cmd == "release_detail";
	bool review = cmd == "release_approve" || cmd == "release_reject";
	Access a;
	if (!load(a, token) || a.user.name.empty())
		return error(res, 401, "访问已撤销");
	const Account& u = a.user;
	Call call;
	call.cmd = cmd;
	call.node = node;
	call.path = id;
	if (req.getHeader("X-Master-Web-Peer") || !a.nodes.count(node) ||
		(!admin_user(u) &&
			!((read || review) && u.nodes == "*" &&
				u.groups == "*" && role(u, "reviewer")))) {
		audit(u, call, req.getRemoteAddr(), 403);
		return error(res, 403, "需要全局发布权限");
	}
	if (!admin::private_folder(admin::releases_dir()))
		return error(res, 500, "无法访问发布目录");
	admin::Descriptor lock(read
			? -1
			: open((filename() + ".lock").c_str(),
				O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC,
				0600));
	if (!read && (!trusted(lock.fd) || flock(lock.fd, LOCK_EX | LOCK_NB)))
		return error(res, 409, "另一项变更正在执行");
	acl::json out;
	Plan p;
	auto finish = [&](int status, const string& message) {
		if (!read)
			audit(u, call, req.getRemoteAddr(), status);
		if (status != 200)
			return error(res, status, message.c_str());
		out.get_root()
			.add_number("status", 200)
			.add_text("msg", message.c_str());
		return send(res, 200, out.get_root().to_string().c_str());
	};
	if (cmd == "release_list") {
		Names ids;
		if (!directory(ids))
			return finish(500, "无法读取发布记录");
		json_node& arr = out.create_array();
		bool pending = admin::has_pending();
		for (const string& key : ids) {
			Plan entry;
			if (!entry.read(key)) {
				pending = true;
				continue;
			}
			json_node& row = out.create_node();
			entry.render(out, row, false);
			arr.add_child(row);
		}
		out.get_root()
			.add_child("data", arr)
			.add_number("pending", pending);
		return finish(200, "ok");
	}
	if (cmd == "release_create")
		call.path = admin::random_key().substr(0, 32);
	else if (cmd != "release_recover" && !p.read(id))
		return finish(404, "未找到发布单");
	if (cmd == "release_detail") {
		p.render(out, out.get_root(), true);
		return finish(200, "ok");
	}
	if (!audit(u, call, req.getRemoteAddr(), 102))
		return error(res, 500, "无法写入审计");
	if (cmd == "release_recover")
		return recover()
			? finish(200, "恢复检查完成")
			: finish(503,
				"存在未恢复项目，请检查文件版本和节点状态");
	if (admin::has_pending())
		return finish(503, "存在未恢复事务，请先执行恢复检查");
	if (cmd == "release_create") {
		p.id = call.path;
		string message;
		int status = create_plan(a, input, p, message);
		if (status != 200)
			return finish(status, message);
	} else if (review) {
		if (p.state != "pending")
			return finish(409, "发布单已不在待审批状态");
		if (u.name == p.author)
			return finish(403, "提交人不能审批自己的发布单");
		if (!eligible(p, u.name))
			return finish(403, "不在目标配置的审批名单内");
		p.reviewer = u.name;
		p.decision = field(input, "reason");
		if (p.decision.size() > 256)
			return finish(400, "审批意见过长");
		p.state = cmd == "release_approve" ? "ready" : "rejected";
	} else {
		bool cancel = cmd == "release_cancel";
		if (cancel && contains("pending,ready", p.state)) {
			p.state = "cancelled";
			p.executor = u.name;
		} else {
			string message;
			int status = launch(a, cmd, p, lock.fd, message);
			if (status != 200)
				return finish(status, message);
			out.get_root().add_text("id", p.id.c_str());
			return finish(
				200, "任务已启动，可在发布中心查看进度");
		}
	}
	if (!p.save())
		return finish(500, "保存发布单失败，请检查磁盘空间");
	publish_event(p);
	out.get_root()
		.add_text("state", p.state.c_str())
		.add_text("id", p.id.c_str());
	return finish(
		200, p.state == "pending" ? "已提交审批" : "发布单已更新");
}
} // namespace releases
