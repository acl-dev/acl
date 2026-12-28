#pragma once

namespace manuals
{
bool valid_name(const string& name)
{
	return name_ok(name) && name[0] != '.' && name.size() > 3 &&
		name.compare(name.size() - 3, 3, ".md") == 0;
}

bool valid_file(const struct stat& st)
{
	return S_ISREG(st.st_mode) && st.st_nlink == 1 &&
		st.st_size > 0 && st.st_size <= 1024 * 1024;
}

bool list_files(HttpResponse& res, DIR* dir)
{
	Names files;
	while (dirent* entry = readdir(dir)) {
		const char* name = entry->d_name;
		struct stat st;
		if (!valid_name(name))
			continue;
		if (fstatat(dirfd(dir), name, &st, AT_SYMLINK_NOFOLLOW)
			== 0 && valid_file(st))
			files.insert(name);
	}
	acl::json out;
	json_node& rows = out.create_array();
	for (const auto& name : files)
		rows.add_child(out.create_node().add_text(
			"name", name.c_str()));
	out.get_root().add_number("status", 200).add_child("data", rows);
	return send(res, 200, out.get_root().to_string().c_str());
}

bool read_file(int dir, const string& name, string& text)
{
	if (!valid_name(name))
		return false;
	int flags = O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK;
	int fd = openat(dir, name.c_str(), flags);
	if (fd < 0)
		return false;
	struct stat st;
	bool ok = fstat(fd, &st) == 0 && valid_file(st);
	if (ok)
		text.resize((size_t) st.st_size);
	size_t pos = 0;
	while (pos < text.size()) {
		ssize_t len = read(fd, &text[pos], text.size() - pos);
		if (len < 0 && errno == EINTR)
			continue;
		if (len <= 0)
			break;
		pos += (size_t) len;
	}
	close(fd);
	return ok && pos == text.size();
}

// Help always belongs to this console, even for remote management nodes.
bool serve(HttpResponse& res, const string& name)
{
	int flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
	int fd = web_doc_root && *web_doc_root == '/'
		? open(web_doc_root, flags) : -1;
	if (fd < 0)
		return error(res, 404, "Help directory unavailable");
	if (name.empty()) {
		DIR* dir = fdopendir(fd);
		if (!dir) {
			close(fd);
			return error(res, 503, "Help directory unavailable");
		}
		bool ok = list_files(res, dir);
		closedir(dir);
		return ok;
	}
	string text;
	bool ok = read_file(fd, name, text);
	close(fd);
	if (!ok)
		return error(res, 404, "Help document unavailable");
	return send(res, 200, text, "text/markdown; charset=utf-8");
}
} // namespace manuals
