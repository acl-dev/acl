// Targets come only from an operator-owned file on the executing node.
bool loopback(const string& address)
{
	long long port;
	return address.find("127.0.0.1:") == 0 &&
		Parameters::integer(address.substr(10), 1, 65535, port);
}

struct Probe {
	string address, url;
	long long cpu = 0, memory = 0, oom = 0, exits = 0;

	bool parse(const string& spec)
	{
		std::istringstream row(spec);
		string target, c, m, o, e, extra;
		if (!(row >> target >> c >> m >> o >> e) || (row >> extra) ||
			!Parameters::integer(c, 0, 100, cpu) ||
			!Parameters::integer(m, 0, 100, memory) ||
			!Parameters::integer(o, 0, 1, oom) ||
			!Parameters::integer(e, 0, 10000, exits))
			return false;
		if (target == "-")
			return true;
		size_t pos = target.find('/');
		address = target.substr(0, pos);
		if (pos != string::npos)
			url = target.substr(pos);
		return loopback(address);
	}
	bool ping() const
	{
		if (address.empty())
			return true;
		if (url.empty()) {
			acl::socket_stream stream;
			return stream.open(address.c_str(), 2, 2);
		}
		acl::http_request http(address.c_str(), 2, 2);
		http.request_header()
			.set_method("GET")
			.set_url(url.c_str())
			.set_keep_alive(false);
		return http.request(NULL, 0) && http.http_status() >= 200 &&
			http.http_status() < 300;
	}
};
