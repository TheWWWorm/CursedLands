// Parses the level script of every maps/*.mob and reports the parse errors,
// the script counts and how often each world builtin is called (user scripts
// excluded). Usage:
//   eiscript_probe <game root>
// The game root is the folder holding res/ and maps/. Nothing is written.
#include "../EIFormats.h"
#include "../EIScript.h"

#include <cstdio>
#include <filesystem>
#include <map>
#include <set>
#include <string>

using namespace ei;

static void countNode(const script::Node& n, const script::Program& p, std::map<std::string, int>& out) {
	if (n.kind == script::Node::Call && !p.scripts.count(n.text)) ++out[n.text];
	for (const auto& a : n.args) countNode(a, p, out);
}

static void countBody(const std::vector<script::Stmt>& body, const script::Program& p, std::map<std::string, int>& out) {
	for (const auto& s : body) {
		if (s.kind == script::Stmt::Call && !p.scripts.count(s.name)) ++out[s.name];
		countNode(s.expr, p, out);
		for (const auto& a : s.args) countNode(a, p, out);
		countBody(s.body, p, out);
	}
}

int main(int argc, char** argv) {
	if (argc < 2) {
		std::fprintf(stderr, "usage: eiscript_probe <game root>\n");
		return 2;
	}
	GameData data;
	std::string error;
	if (!data.open(argv[1], &error)) {
		std::fprintf(stderr, "%s\n", error.c_str());
		return 1;
	}
	std::map<std::string, int> total;
	std::map<std::string, std::set<std::string>> maps;
	int errors = 0;
	std::set<std::string> names;
	for (const auto& e : std::filesystem::directory_iterator(std::filesystem::path(argv[1]) / "maps"))
		if (e.path().extension() == ".mob") names.insert(e.path().stem().string());
	for (const std::string& name : names) {
		Mob mob = Mob::load(data.readFile("maps/" + name + ".mob"));
		if (mob.scriptText.empty()) continue;
		script::Program p = script::Program::parse(mob.scriptText);
		std::map<std::string, int> calls;
		for (const auto& s : p.scripts)
			for (const auto& b : s.second.blocks) {
				for (const auto& c : b.conds) countNode(c, p, calls);
				countBody(b.body, p, calls);
			}
		countBody(p.world, p, calls);
		errors += int(p.errors.size());
		std::printf("%-18s scripts %4zu globals %3zu errors %zu builtins %zu\n", name.c_str(), p.scripts.size(), p.globals.size(),
			p.errors.size(), calls.size());
		for (const auto& msg : p.errors) std::printf("  error %s\n", msg.c_str());
		for (const auto& [k, v] : calls) {
			total[k] += v;
			maps[k].insert(name);
		}
	}
	std::printf("calls maps builtin\n");
	for (const auto& [k, v] : total) std::printf("%6d %4zu %s\n", v, maps[k].size(), k.c_str());
	std::printf("parse errors %d\n", errors);
	return errors ? 1 : 0;
}
