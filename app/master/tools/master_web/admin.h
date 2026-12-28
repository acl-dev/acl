// Included inside console.cpp's private namespace. No paths come from HTTP.
namespace admin
{
const size_t max_size = 256 * 1024;
const char* const commands =
	"config_health,config_validate,config_publish,config_list,"
	"config_read,config_save,config_backup,config_restore,"
	"user_list,user_create,user_update,user_rotate,user_delete";

struct Descriptor {
	int fd;
	explicit Descriptor(int n) : fd(n) {}
	~Descriptor()
	{
		if (fd >= 0)
			close(fd);
	}
	Descriptor(const Descriptor&) = delete;
	Descriptor& operator=(const Descriptor&) = delete;
};

string random_key()
{
	unsigned char bytes[32];
	Descriptor d(open("/dev/urandom", O_RDONLY | O_CLOEXEC));
	if (d.fd < 0 || read(d.fd, bytes, sizeof(bytes)) != sizeof(bytes))
		return "";
	const char* hex = "0123456789abcdef";
	string result;
	for (unsigned char b : bytes) {
		result += hex[b >> 4];
		result += hex[b & 15];
	}
	return result;
}

string revision(const struct stat& st)
{
#ifdef __APPLE__
	const auto& t = st.st_ctimespec;
#else
	const auto& t = st.st_ctim;
#endif
	std::ostringstream out;
	out << st.st_dev << '-' << st.st_ino << '-' << st.st_size << '-'
	    << t.tv_sec << '-' << t.tv_nsec;
	return out.str();
}

struct Document {
	struct stat st;
	string path, text, rev;
	bool read_file(const string& file, bool secret = true,
		size_t ceiling = max_size + 8192)
	{
		path = file;
		Descriptor d(open(file.c_str(),
			O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
		if (d.fd < 0 || fstat(d.fd, &st) || !S_ISREG(st.st_mode) ||
			st.st_nlink != 1 ||
			(st.st_uid != 0 && st.st_uid != geteuid()) ||
			(st.st_mode & 0022) || (secret && !trusted(d.fd)))
			return false;
		rev = revision(st);
		char buf[4096];
		ssize_t n;
		while ((n = read(d.fd, buf, sizeof(buf))) > 0) {
			text.append(buf, n);
			if (text.size() > ceiling)
				return false;
		}
		struct stat after;
		return n == 0 && text.find('\0') == string::npos &&
			!fstat(d.fd, &after) && rev == revision(after);
	}
};

bool write_all(int fd, const string& body)
{
	size_t offset = 0;
	while (offset < body.size()) {
		ssize_t n =
			write(fd, body.data() + offset, body.size() - offset);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return false;
		offset += n;
	}
	return fsync(fd) == 0;
}

int replace_file(const Document& doc, const string& next)
{
	if (next.size() > max_size)
		return 413;
	string dir = doc.path.substr(0, doc.path.find_last_of('/') + 1);
	if (dir.empty())
		dir = "./";
	string tmp = dir + ".master-web-XXXXXX";
	Descriptor d(mkstemp(&tmp[0]));
	if (d.fd < 0)
		return 500;
	struct stat current;
	int status = 500;
	if (!fchown(d.fd, doc.st.st_uid, doc.st.st_gid) &&
		!fchmod(d.fd, doc.st.st_mode & 0777) &&
		write_all(d.fd, next)) {
		if (lstat(doc.path.c_str(), &current) ||
			revision(current) != doc.rev)
			status = 409;
		else if (!rename(tmp.c_str(), doc.path.c_str())) {
			Descriptor parent(open(dir.c_str(),
				O_RDONLY | O_DIRECTORY | O_CLOEXEC));
			if (parent.fd < 0 || fsync(parent.fd))
				logger_warn("cannot sync configuration "
				"directory");
			return 200;
		}
	}
	unlink(tmp.c_str());
	return status;
}

bool valid_set(
	const string& csv, const Strings* nodes = NULL, bool roles = false)
{
	if (!roles && csv == "*")
		return true;
	if (csv.empty() || csv.back() == ',')
		return false;
	std::istringstream parts(csv);
	string part;
	Names seen;
	while (std::getline(parts, part, ',')) {
		if (!name_ok(part) || !seen.insert(part).second ||
			(nodes && !nodes->count(part)))
			return false;
		if (roles &&
			!contains("viewer,operator,monitor,resource_admin,"
				"auditor,admin",
				part))
			return false;
	}
	return true;
}

int users(const Access& a, const Call& c, json_node& input, acl::json& out)
{
	Document doc;
	if (!doc.read_file(filename()))
		return 500;
	const bool listing = c.cmd == "user_list";
	const string id = c.path;
	if (!listing && id == a.user.name)
		return 403;
	if (!listing && field(input, "revision") != doc.rev)
		return 409;
	string next, old_key, line;
	json_node& arr = out.create_array();
	std::istringstream lines(doc.text);
	while (std::getline(lines, line)) {
		std::istringstream fields(line);
		string kind, name, roles, nodes, key, groups;
		if ((fields >> kind) && kind == "user") {
			if (!(fields >> name >> roles >> nodes >> key))
				return 500;
			if (!(fields >> groups))
				groups = "*";
		}
		if (kind == "user" && listing) {
			json_node& entry = out.create_node();
			entry.add_text("name", name.c_str());
			entry.add_text("roles", roles.c_str());
			entry.add_text("nodes", nodes.c_str());
			entry.add_text("groups", groups.c_str());
			entry.add_text("revision", doc.rev.c_str());
			arr.add_child(entry);
		} else if (kind == "user" && name == id) {
			if (contains(roles, "reviewer"))
				return 403;
			old_key = key;
			if (c.cmd != "user_rotate")
				continue;
			string generated = random_key();
			if (generated.empty())
				return 500;
			out.get_root().add_text("token", generated.c_str());
			line = "user " + name + " " + roles + " " + nodes +
				" " + generated + " " + groups;
			if (line.size() >= 4095)
				return 400;
		}
		next += line;
		if (!lines.eof())
			next += "\n";
	}
	if (listing) {
		out.get_root().add_child("data", arr);
		return 200;
	}
	if ((c.cmd == "user_create") != old_key.empty())
		return 409;
	if (c.cmd == "user_create" || c.cmd == "user_update") {
		string roles = field(input, "roles"),
		       nodes = field(input, "nodes"),
		       groups = field(input, "groups");
		if (!valid_set(roles, NULL, true) ||
			!valid_set(nodes, &a.nodes) || !valid_set(groups))
			return 400;
		if (old_key.empty()) {
			old_key = random_key();
			if (old_key.empty())
				return 500;
			out.get_root().add_text("token", old_key.c_str());
		}
		string record = "user " + id + " " + roles + " " + nodes +
			" " + old_key + " " + groups + "\n";
		if (record.size() >= 4096)
			return 400;
		if (!next.empty() && next.back() != '\n')
			next += '\n';
		next += record;
	}
	return replace_file(doc, next);
}

// Separate from the access file so older web binaries can read the same
// accounts.
int config_map(const string& node, Strings& paths)
{
	Document map;
	struct stat info;
	if (lstat((filename() + ".configs").c_str(), &info))
		return errno == ENOENT ? 200 : 500;
	if (!map.read_file(filename() + ".configs"))
		return 500;
	std::istringstream lines(map.text);
	string line;
	while (std::getline(lines, line)) {
		std::istringstream row(line);
		string host, id, path, extra;
		if (!(row >> host) || host[0] == '#')
			continue;
		if (!(row >> id >> path) || (row >> extra) ||
			!name_ok(host) || !name_ok(id) || path[0] != '/' ||
			path.size() > 4095 || path.size() < 4 ||
			path.substr(path.size() - 3) != ".cf")
			return 500;
		if (host == node &&
			!paths.insert(std::make_pair(id, path)).second)
			return 500;
	}
	return 200;
}

bool version_id(const string& s)
{
	return s.size() == 32 &&
		s.find_first_not_of("0123456789abcdef") == string::npos;
}

int snapshot(const string& dir, const Document& doc, const string& user,
	const string& action, string& id)
{
	id = random_key().substr(0, 32);
	if (id.empty())
		return 500;
	string file = dir + "/" + id;
	Descriptor d(open(file.c_str(),
		O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
	if (d.fd < 0)
		return 500;
	const string header = doc.path + "\n" + user + " " + action + "\n";
	if (write_all(d.fd, header + doc.text)) {
		Descriptor folder(open(
			dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
		if (folder.fd >= 0 && !fsync(folder.fd))
			return 200;
	}
	unlink(file.c_str());
	return 500;
}

bool version(const string& dir, const string& id, const string& path,
	Document& doc, string& user, string& action)
{
	if (!version_id(id) || !doc.read_file(dir + "/" + id))
		return false;
	size_t first = doc.text.find('\n'),
	       second = doc.text.find('\n', first + 1);
	if (first == string::npos || second == string::npos ||
		doc.text.substr(0, first) != path)
		return false;
	std::istringstream header(
		doc.text.substr(first + 1, second - first - 1));
	doc.text.erase(0, second + 1);
	return !!(header >> user >> action);
}

// Reject legacy encodings rather than silently saving browser replacement
// characters.
bool utf8_text(const string& text)
{
	for (size_t i = 0; i < text.size();) {
		unsigned char b = text[i++];
		if (b < 128) {
			if (b < 32 && b != '\n' && b != '\r' && b != '\t')
				return false;
			continue;
		}
		if (b < 0xc2 || b > 0xf4)
			return false;
		size_t n = b < 0xe0 ? 1 : b < 0xf0 ? 2 : 3;
		if (i + n > text.size())
			return false;
		unsigned char second = text[i];
		if ((b == 0xe0 && second < 0xa0) ||
			(b == 0xed && second >= 0xa0) ||
			(b == 0xf0 && second < 0x90) ||
			(b == 0xf4 && second >= 0x90))
			return false;
		while (n--)
			if ((text[i++] & 0xc0) != 0x80)
				return false;
	}
	return true;
}

bool config_structure(const string& text)
{
	// Service-specific keys and values are interpreted by the
	// application.
	std::istringstream lines(text);
	string line;
	int depth = 0;
	bool assignment = false;
	while (std::getline(lines, line)) {
		size_t first = line.find_first_not_of(" \t\r");
		if (first == string::npos || line[first] == '#')
			continue;
		// ACL accepts both "service name {" and a separate brace.
		if (line.compare(first, 7, "service") == 0 &&
			line.find('=') == string::npos) {
			std::istringstream header(line);
			string kind, name, brace;
			if ((header >> kind >> name >> brace) &&
				kind == "service" && brace == "{")
				++depth;
			continue;
		}
		if (line[first] == '{' || line[first] == '}') {
			depth += line[first] == '{' ? 1 : -1;
			if (depth < 0)
				return false;
		} else if (line.find('=', first + 1) != string::npos &&
			line[first] != '=')
			assignment = true;
	}
	return depth == 0 && assignment;
}

bool private_folder(const string& dir)
{
	if (mkdir(dir.c_str(), 0700) && errno != EEXIST)
		return false;
	struct stat st;
	return !lstat(dir.c_str(), &st) && S_ISDIR(st.st_mode) &&
		st.st_uid == geteuid() && !(st.st_mode & 0077);
}

#include "validation.h"
#include "health.h"
#include "deployment.h"
#include "sample.h"
#include "journal.h"
} // namespace admin

#include "group_store.h"

namespace admin
{

int configs(const Access& a, const Call& c, json_node& input, acl::json& out,
	const Deployment& policy, string& message)
{
	Strings paths;
	if (config_map(c.node, paths) != 200)
		return 500;
	json_node& arr = out.create_array();
	if (c.cmd == "config_list") {
		for (const auto& p : paths) {
			json_node& row = out.create_node();
			row.add_text("id", p.first.c_str());
			row.add_text("path", p.second.c_str());
			row.add_number("publish", policy.mode(p.first));
			if (policy.review.count(p.first))
				row.add_number("approval", 1);
			arr.add_child(row);
		}
		out.get_root().add_child("data", arr);
		return 200;
	}
	if (!paths.count(c.path))
		return 403;
	const string& path = paths[c.path];
	Document doc;
	if (!doc.read_file(path, false) || doc.text.size() > max_size ||
		!utf8_text(doc.text))
		return 422;
	const string root = filename() + ".versions";
	const string host = root + "/node-" + c.node,
		     dir = host + "/file-" + c.path;
	if (!private_folder(root) || !private_folder(host) ||
		!private_folder(dir))
		return 500;
	string id = field(input, "version"), user, action;
	Document prior;
	bool publish = c.cmd == "config_publish",
	     validate = c.cmd == "config_validate";
	if (c.cmd != "config_read" && doc.rev != field(input, "revision"))
		return 409;
	if (c.cmd == "config_restore" ||
		(!id.empty() &&
			(c.cmd == "config_read" || publish || validate))) {
		if (!version(dir, id, path, prior, user, action) ||
			!utf8_text(prior.text))
			return 404;
	}
	std::vector<Backup> items;
	string spec = policy.probes.count(c.path) ? policy.probes.at(c.path)
				: " - 0 0 0 0";
	if (c.cmd == "config_health" || c.cmd == "config_read")
		out.get_root().add_text("health_policy", spec.c_str());
	if (c.cmd == "config_health")
		return sample(a.nodes.at(c.node), path,
			policy.services.count(c.path), spec, out, message);
	if (c.cmd == "config_read") {
		if (!history(policy, dir, path, items))
			return 500;
		if (!id.empty() && access((dir + "/" + id).c_str(), F_OK))
			return 404;
		out.get_root()
			.add_text("revision", doc.rev.c_str())
			.add_text("content", doc.text.c_str())
			.add_number("keep_count", policy.count)
			.add_number("keep_days", policy.days)
			.add_number("release_protocol", 1)
			.add_number("approval", policy.review.count(c.path))
			.add_number("publish", policy.mode(c.path));
		Document receipt;
		if (receipt.read_file(dir + "/.receipt")) {
			string ref, rev;
			std::istringstream row(receipt.text);
			if ((row >> ref >> rev) && version_id(ref) &&
				rev == doc.rev)
				out.get_root().add_text(
				"last_release", ref.c_str());
		}
		if (!id.empty())
			out.get_root().add_text(
				"previous", prior.text.c_str());
		for (const auto& b : items) {
			json_node& row = out.create_node();
			row.add_text("version", b.id.c_str());
			row.add_text("user", b.user.c_str());
			row.add_text("action", b.action.c_str());
			row.add_number("timestamp", b.seconds);
			arr.add_child(row);
		}
		out.get_root().add_child("data", arr);
		return 200;
	}
	string saved;
	if (c.cmd == "config_backup") {
		int rc = snapshot(dir, doc, a.user.name, c.cmd, saved);
		if (rc != 200)
			return rc;
		return history(policy, dir, path, items, saved) ? 200 : 500;
	}
	if (input["version"] && input["content"])
		return 400;
	string next = !id.empty() ? prior.text : field(input, "content");
	if (next.size() > max_size)
		return 413;
	Parameters candidate;
	if (!utf8_text(next) || !config_structure(next))
		return 400;
	if (!candidate.parse(next)) {
		message = candidate.issue;
		return 400;
	}
	if (!policy.group_dir.empty() &&
		candidate.values.count("master_resource_group")) {
		groups::Store store;
		string group = candidate.values["master_resource_group"];
		if (!store.load_dir(policy.group_dir, message) ||
			!store.entries.count(group)) {
			message = "请检查资源组目录及目标组名称";
			return 400;
		}
	}
	if (validate) {
		message = "已通过内置参数检查，业务参数请另行确认";
		return 200;
	}
	if (next == doc.text)
		return 400;
	Service before;
	const string& addr = a.nodes.at(c.node);
	int expected = 0;
	string handler;
	if (publish && policy.handlers.count(c.path)) {
		handler = policy.handlers.at(c.path);
		if (!trusted_handler(handler)) {
			message = "发布程序不受信任或当前系统不支持";
			return 403;
		}
		for (const auto& item : paths)
			if (item.second == handler)
				return 403;
	} else if (publish) {
		if (!policy.services.count(c.path))
			return 403;
		Parameters original;
		if (!original.parse(doc.text) || !before.read(addr, path) ||
			before.prefork <= 0 ||
			before.pids.size() < (size_t)before.prefork ||
			before.pids.count(std::to_string(getpid()))) {
			message = "发布需要已注册且健康的预启动服务，"
				"不能发布当前控制台自身";
			return 409;
		}
		for (const char* k : {"master_command", "master_service",
			     "master_type", "master_disable", "master_chroot",
			     "master_unpriv", "master_private",
			     "master_reuseport", "master_stop_kill"}) {
			if (original.values[k] != candidate.values[k]) {
				message = string("重启不会完整更新 ") + k +
				"，请另行安排停启";
				return 400;
			}
		}
		expected = atoi(candidate.values["master_prefork"].c_str());
		if (expected <= 0) {
			message = "发布须保留正数 "
				"master_prefork，才能验证新进程";
			return 400;
		}
	}
	if (snapshot(dir, doc, a.user.name, c.cmd, saved) != 200)
		return 500;
	int code = publish ? publish_file(a, c, doc, next, handler, before,
				expected, dir, message)
			   : replace_file(doc, next);
	if (code == 200 && publish) {
		Document applied;
		if (!applied.read_file(doc.path, false) ||
			applied.text != next)
			return 503;
		out.get_root().add_text(
			"applied_revision", applied.rev.c_str());
	}
	if (code == 200 && (policy.count || policy.days) &&
		!history(policy, dir, path, items, saved))
		message += " 已写入，但历史清理失败";
	return code;
}

bool handle(HttpRequest& req, HttpResponse& res, json_node& input,
	const string& token)
{
	Call c;
	c.cmd = field(input, "cmd");
	c.node = field(input, "node");
	c.path = field(input, "id");
	const bool account = c.cmd.find("user_") == 0;
	const bool listing = c.cmd == "user_list" || c.cmd == "config_list";
	const bool change = !listing && c.cmd != "config_read" &&
		c.cmd != "config_validate" && c.cmd != "config_health";
	Names fields;
	for (json_node* v = input.first_child(); v; v = input.next_child()) {
		if (!v->tag_name() || !fields.insert(v->tag_name()).second ||
			!v->is_string() ||
			!contains("cmd,node,id,roles,nodes,groups,revision,"
				"content,version,release_ref",
				v->tag_name()))
			return error(res, 400, "无效的请求字段");
	}
	if (!name_ok(c.node) || (!listing && !name_ok(c.path)))
		return error(res, 400, "无效标识");
	Deployment policy;
	if (!account && !policy.load_policy(c.node))
		return error(res, 500, "部署策略文件或权限无效");
	bool local = policy.endpoint.empty();
	bool exclusive = local &&
		(change ||
			(c.cmd == "config_read" &&
				(policy.count || policy.days ||
				req.getHeader("X-Master-Web-Peer"))));
	Descriptor lock(exclusive ? open((filename() + ".lock").c_str(),
				O_RDWR | O_CREAT | O_NOFOLLOW |
				O_CLOEXEC | O_NONBLOCK,
				0600)
				: -1);
	if (exclusive &&
		(!trusted(lock.fd) || flock(lock.fd, LOCK_EX | LOCK_NB)))
		return error(res, 503, "无法锁定文件，请重试");
	Access a;
	if (!load(a, token) || a.user.name.empty())
		return error(res, 401, "访问已撤销");
	const Account& u = a.user;
	bool agent = local && !account && u.roles == "config_agent" &&
		u.nodes == c.node && u.groups == "*";
	if ((req.getHeader("X-Master-Web-Peer") && !agent) ||
		!a.nodes.count(c.node) ||
		(!agent &&
			(u.nodes != "*" || u.groups != "*" ||
				!role(u, "admin")))) {
		audit(u, c, req.getRemoteAddr(), 403);
		return error(res, 403, "当前账号没有配置或账号管理权限");
	}
	if (input["release_ref"]) {
		c.reason = field(input, "release_ref");
		if (!agent || c.cmd != "config_publish" ||
			!version_id(c.reason))
			return error(res, 403, "无效的发布凭据");
	}
	if (change && !account && c.cmd != "config_backup" &&
		policy.review.count(c.path)) {
		audit(u, c, req.getRemoteAddr(), 403);
		return error(res, 403, "此配置须通过发布单审批");
	}
	if (change && !account && local && has_pending())
		return error(res, 503, "存在未完成的发布事务，请先恢复");
	if (change && !audit(u, c, req.getRemoteAddr(), 102))
		return error(res, 500, "无法写入审计记录");
	acl::json out;
	string message;
	acl::string body;
	int code = account ? users(a, c, input, out)
		: local	   ? configs(a, c, input, out, policy, message)
			   : proxy(policy, c, input, body);
	if (change && !audit(u, c, req.getRemoteAddr(), code))
		logger_error("cannot audit administration result");
	if (!local) {
		res.setHeader("X-Master-Web-Source", "peer");
		if (policy.review.count(c.path))
			res.setHeader("X-Master-Web-Approval", "1");
		if (code == 502)
			return error(res, 502,
				"远端无响应或认证失败，"
				"请核对远端状态后再操作");
		return send(res, code, body.c_str());
	}
	if (!message.empty()) {
		if (code != 200)
			return error(res, code, message.c_str());
		out.get_root().add_text("msg", message.c_str());
	}
	if (code != 200) {
		const char* msg = code == 409
			? "内容已更新或账号冲突，请刷新后重试"
			: code == 403 ? "未登记该文件或禁止修改自身账号"
			: code == 404 ? "备份不存在或不属于此文件"
			: code == 413 ? "文件超过 256 KiB"
			: code == 422 ? "无法读取配置，请检查 UTF-8 "
				"编码、文件大小、类型和权限"
			: code == 400
			? "请检查权限范围、配置赋值、花括号及文件是否有变化"
			: "请检查配置清单、目录权限及备份空间";
		return error(res, code, msg);
	}
	out.get_root().add_number("status", 200);
	return send(res, 200, out.get_root().to_string().c_str());
}
} // namespace admin
