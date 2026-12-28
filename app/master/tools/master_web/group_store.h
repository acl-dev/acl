// The operator selects one dedicated directory, never a path from a request.
namespace groups
{
using admin::Document;
using admin::Parameters;

bool valid_id(const string& id)
{
	return name_ok(id) && id[0] != '.';
}

struct Group {
	Document doc;
	string id, parent, lineage;

	bool parse(string& why)
	{
		static const char fields[] =
			"group,parent,cpu_percent,cpu_period_us,cpu_burst_us,"
			"cpu_weight,tasks_max,memory_max,memory_high,"
			"memory_low,memory_min,memory_swap_max,"
			"memory_oom_group,alert_oom,alert_cpu_percent,"
			"alert_memory_percent,alert_tasks_percent,"
			"alert_notify_addr,alert_notify_recipients";
		if (!admin::utf8_text(doc.text) ||
			doc.text.size() > admin::max_size)
			return false;
		std::istringstream lines(doc.text);
		Names seen;
		string line;
		while (std::getline(lines, line)) {
			line = Parameters::trim(line);
			if (line.empty() || line[0] == '#')
				continue;
			size_t eq = line.find('=');
			string k = Parameters::trim(line.substr(0, eq));
			if (eq == string::npos || k.find("resource_") ||
				!contains(fields, k.substr(9)) ||
				!seen.insert(k).second ||
				Parameters::trim(line.substr(eq + 1)).empty())
				return false;
		}
		Parameters params;
		if (!params.parse(doc.text)) {
			why = params.issue;
			return false;
		}
		id = params.values["resource_group"];
		parent = params.values["resource_parent"];
		return valid_id(id) && (parent.empty() || valid_id(parent));
	}
};

struct Store {
	string dir;
	std::map<string, Group> entries;

	bool resolve(string id, string& path) const
	{
		Names seen;
		path.clear();
		while (!id.empty()) {
			if (!entries.count(id) || !seen.insert(id).second ||
				seen.size() > 16)
				return false;
			path = path.empty() ? id : id + "/" + path;
			id = entries.at(id).parent;
		}
		return true;
	}

	bool tree(string& why)
	{
		for (auto& kv : entries) {
			if (!resolve(kv.first, kv.second.lineage)) {
				why = "父组不存在、循环或超过 16 层";
				return false;
			}
		}
		return true;
	}

	bool load_dir(const string& path, string& why)
	{
		char real[PATH_MAX];
		struct stat st;
		if (!realpath(path.c_str(), real) || path != real ||
			lstat(real, &st) || !S_ISDIR(st.st_mode) ||
			(st.st_uid != geteuid() && st.st_uid != 0) ||
			(st.st_mode & 0022))
			return false;
		dir = path;
		DIR* dp = opendir(real);
		if (!dp)
			return false;
		bool ok = true;
		while (dirent* d = readdir(dp)) {
			string file = d->d_name;
			size_t dot = file.rfind('.');
			if (file[0] == '.' || dot == string::npos)
				continue;
			string ext = file.substr(dot);
			if (ext != ".cf" && ext != ".conf")
				continue;
			Group g;
			if (!g.doc.read_file(dir + "/" + file, false) ||
				!g.parse(why) || entries.count(g.id)) {
				ok = false;
				break;
			}
			entries.emplace(g.id, g);
		}
		closedir(dp);
		return ok && tree(why);
	}

	void render(acl::json& out) const
	{
		json_node& list = out.create_array();
		for (const auto& kv : entries) {
			const Group& g = kv.second;
			json_node& row = out.create_node();
			row.add_text("id", g.id.c_str())
				.add_text("parent", g.parent.c_str())
				.add_text("lineage", g.lineage.c_str())
				.add_text("revision", g.doc.rev.c_str())
				.add_text("content", g.doc.text.c_str());
			list.add_child(row);
		}
		out.get_root().add_child("data", list);
	}

	int create(const Group& g)
	{
		string path = dir + "/" + g.id + ".cf";
		string tmp = dir + "/.group-XXXXXX";
		admin::Descriptor fd(mkstemp(&tmp[0]));
		if (fd.fd < 0)
			return 500;
		bool ok = admin::write_all(fd.fd, g.doc.text);
		int code = 500;
		if (ok && !link(tmp.c_str(), path.c_str()))
			code = 200;
		else if (ok && errno == EEXIST)
			code = 409;
		unlink(tmp.c_str());
		return admin::sync_dir(dir) ? code : 500;
	}
};
} // namespace groups
