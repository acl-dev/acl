// All mutations use the same inter-process lock as config_save. Readers see
// only complete files. No transaction depends on version-retention settings.
const size_t journal_limit = 24 * 1024 * 1024;

string releases_dir()
{
	return filename() + ".releases";
}
string pending_path()
{
	return releases_dir() + "/pending";
}

bool sync_dir(const string& dir)
{
	Descriptor folder(open(dir.c_str(),
		O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
	return folder.fd >= 0 && !fsync(folder.fd);
}

bool durable(const string& path, const string& data)
{
	if (data.size() > journal_limit)
		return false;
	string dir = path.substr(0, path.rfind('/'));
	string tmp = dir + "/.tmp.XXXXXX";
	Descriptor fd(mkstemp(&tmp[0]));
	if (fd.fd < 0)
		return false;
	if (!write_all(fd.fd, data) || rename(tmp.c_str(), path.c_str())) {
		unlink(tmp.c_str());
		return false;
	}
	return sync_dir(dir);
}

bool read_record(const string& path, acl::json& json)
{
	Document file;
	if (!file.read_file(path, true, journal_limit))
		return false;
	json.update(file.text.c_str());
	return json.finish() && json.get_root().is_object();
}

bool has_pending()
{
	struct stat st;
	return !lstat(pending_path().c_str(), &st) || errno != ENOENT;
}

bool clear_pending()
{
	return !unlink(pending_path().c_str()) && sync_dir(releases_dir());
}

bool prepare(const Call& c, const Document& doc, const string& next,
	const string& handler, const string& addr, int prefork,
	const Account& actor)
{
	string dir = releases_dir();
	if (has_pending() || !private_folder(dir) ||
		!sync_dir(dir.find('/') == string::npos
				? "."
				: dir.substr(0, dir.rfind('/') + 1)))
		return false;
	acl::json data;
	data.get_root()
		.add_text("node", c.node.c_str())
		.add_text("id", c.path.c_str())
		.add_text("path", doc.path.c_str())
		.add_text("old", doc.text.c_str())
		.add_text("next", next.c_str())
		.add_text("revision", doc.rev.c_str())
		.add_text("user", actor.name.c_str())
		.add_text("handler", handler.c_str())
		.add_text("address", addr.c_str())
		.add_number("prefork", prefork);
	return durable(pending_path(), data.get_root().to_string().c_str());
}

// Recover only the exact local binding, never follow a reconfigured peer.
// A second interruption after the file rollback just repeats the runtime
// check.
bool recover_target(const Access& a)
{
	if (!has_pending())
		return true;
	acl::json data;
	if (!read_record(pending_path(), data))
		return false;
	json_node& r = data.get_root();
	Call c;
	c.cmd = "config_recover";
	c.node = field(r, "node");
	c.path = field(r, "id");
	Account actor;
	actor.name = field(r, "user");
	string old = field(r, "old"), next = field(r, "next"),
	       handler = field(r, "handler"), addr = field(r, "address");
	Strings paths;
	Deployment policy;
	if (old.empty() || next.empty() || !a.nodes.count(c.node) ||
		a.nodes.at(c.node) != addr || !policy.load_policy(c.node) ||
		!policy.endpoint.empty() ||
		config_map(a, c.node, paths, policy) != 200 ||
		!paths.count(c.path) ||
		paths.at(c.path) != field(r, "path") ||
		(handler.empty() ? !policy.services.count(c.path)
				: policy.handlers[c.path] != handler))
		return false;
	Document disk;
	if (!disk.read_file(paths.at(c.path), false))
		return false;
	if (!audit(actor, c, "recovery", 102))
		return false;
	bool ok = disk.rev == field(r, "revision") && disk.text == old;
	if (!ok) {
		if (disk.text == next &&
			(field(r, "installed").empty() ||
				field(r, "installed") == disk.rev)) {
			if (replace_file(disk, old) != 200)
				return false;
		} else if (disk.text != old) {
			audit(actor, c, "recovery", 409);
			return false;
		}
		if (!handler.empty())
			ok = run_handler(handler, true);
		else {
			Service live;
			int expected = atoi(field(r, "prefork").c_str());
			ok = expected > 0 && live.read(addr, disk.path) &&
				!live.pids.count(std::to_string(getpid())) &&
				restart_and_check(
				addr, disk.path, live.pids, expected);
		}
	}
	if (ok)
		ok = clear_pending();
	audit(actor, c, "recovery", ok ? 200 : 503);
	return ok;
}

int publish_file(const Access& a, const Call& c, const Document& doc,
	const string& next, const string& handler, const Service& before,
	int expected, const string& dir, string& message)
{
	const string& addr = a.nodes.at(c.node);
	if (!prepare(c, doc, next, handler, addr, before.prefork, a.user))
		return 503;
	int code = replace_file(doc, next);
	if (code != 200) {
		clear_pending();
		return code;
	}
	Document installed;
	acl::json record;
	if (!installed.read_file(doc.path, false) || installed.text != next ||
		!read_record(pending_path(), record))
		return 503;
	record.get_root().add_text("installed", installed.rev.c_str());
	if (!durable(pending_path(), record.get_root().to_string().c_str()))
		return 503;
	code = activate(addr, doc, next, before, expected, handler, message);
	// Close the gap between a remote commit and the coordinator receiving
	// its reply. A receipt is useful only while that exact file revision
	// is live.
	if (code == 200 && version_id(c.reason)) {
		if (!durable(dir + "/.receipt",
			    c.reason + " " + installed.rev)) {
			message = "无法持久化发布回执，请执行恢复检查";
			return 503;
		}
	}
	if ((code == 200 || code == 424) && !clear_pending()) {
		message = "事务提交未确认，请先检查恢复状态";
		return 503;
	}
	return code;
}
