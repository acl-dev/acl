// Only a local management socket can supply paths on this host.
// Remote deployments perform discovery on their own Web agent.
bool local_socket(const string& addr)
{
	struct stat st;
	return !addr.empty() && addr[0] == '/' &&
		!lstat(addr.c_str(), &st) && S_ISSOCK(st.st_mode) &&
		(!st.st_uid || st.st_uid == geteuid());
}

string setting(acl::json& config, const char* key)
{
	json_node* data = rows(config);
	for (auto* v = data->first_child(); v; v = data->next_child()) {
		string value = field(*v, key);
		if (!value.empty() && value[0] == '/')
			return value;
	}
	return "";
}

// The raw path remains the service key for restart and migration.
// Reject aliases before deriving IDs or checking deployment policies.
string physical(const string& path)
{
	char real[PATH_MAX];
	size_t i = path.rfind('/');
	struct stat st;
	if (path.empty() || path[0] != '/' || path.size() >= PATH_MAX ||
		!realpath(path.substr(0, i).c_str(), real) ||
		stat(real, &st) || !S_ISDIR(st.st_mode) ||
		(st.st_uid && st.st_uid != geteuid()) || (st.st_mode & 0022))
		return "";
	return string(real) + path.substr(i);
}

string service_id(const string& path)
{
	string file = path.substr(path.rfind('/') + 1);
	return file.substr(0, file.rfind('.'));
}

string qualified_id(const string& path)
{
	// Stable across list reorderings. Collisions are checked on insert.
	unsigned long long hash = 14695981039346656037ULL;
	for (unsigned char c : path)
		hash = (hash ^ c) * 1099511628211ULL;
	std::ostringstream id;
	id << "service-" << std::hex << hash;
	return id.str();
}

bool discover_services(const Names& services, const Deployment& policy,
	Strings& paths)
{
	Names used, duplicates, seen;
	for (const auto& item : paths)
		seen.insert(physical(item.second));
	for (const string& path : services) {
		string id = service_id(path);
		if (!used.insert(id).second)
			duplicates.insert(id);
	}
	for (const string& path : services) {
		string full = physical(path);
		if (full.empty())
			continue;
		if (!seen.insert(full).second)
			return false;
		string id = service_id(path);
		if (duplicates.count(id) || id == "main" || !name_ok(id)) {
			if (id != "main" && (policy.mode(id) ||
				policy.review.count(id)))
				return false;
			id = qualified_id(path);
		}
		if (!paths.emplace(id, path).second)
			return false;
	}
	return true;
}

int config_map(const Access& a, const string& node, Strings& paths,
	const Deployment& policy)
{
	const string& addr = a.nodes.at(node);
	if (addr.empty() || addr[0] != '/')
		return 200;
	acl::json list, config;
	if (!local_socket(addr) || !fetch(addr, "list", list) ||
		!fetch(addr, "master_config", config))
		return 502;
	string dir = setting(config, "config_directory");
	if (!dir.empty())
		paths["main"] = dir + "/main.cf";

	// Group files normally belong to the group editor. Only explicit
	// activation policies route them through the release workflow.
	string root = setting(config, "resource_group_directory");
	if (!root.empty() && !policy.handlers.empty()) {
		groups::Store store;
		string why;
		if (!store.load_dir(root, why))
			return 500;
		for (const auto& item : store.entries) {
			if (item.first != "main" &&
				policy.handlers.count(item.first))
				paths[item.first] = item.second.doc.path;
		}
	}
	Names services;
	json_node* items = rows(list);
	for (auto* v = items->first_child(); v; v = items->next_child())
		services.insert(field(*v, "conf"));
	auto catalog = a.catalog.find(node);
	if (catalog != a.catalog.end())
		for (const auto& item : catalog->second)
			services.insert(item.first);
	return discover_services(services, policy, paths) ? 200 : 409;
}
