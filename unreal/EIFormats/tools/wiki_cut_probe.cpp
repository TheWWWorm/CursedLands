// Read-only probe: the Cut content lists on an installed game, as JSON on stdout.
// Compile EIFormats/*.cpp and this file with -I EIFormats.
#include "EIFormats_wikicut.h"
#include <cstdio>
#include <string>

static void list(const char* name, const std::vector<std::string>& rows, bool last = false) {
	std::printf("\"%s\":[", name);
	for (size_t i = 0; i < rows.size(); ++i) std::printf("%s\"%s\"", i ? "," : "", rows[i].c_str());
	std::printf("]%s", last ? "" : ",");
}

int main(int argc, char** argv) {
	if (argc < 2) return 2;
	ei::GameData game;
	std::string error;
	if (!game.open(argv[1], &error)) {
		std::fprintf(stderr, "%s\n", error.c_str());
		return 1;
	}
	ei::wiki::Catalog pages = ei::wiki::build(game, {});
	const ei::wiki::cut::Data data = ei::wiki::cut::find(game, pages);
	std::vector<std::string> palettes, faces, models;
	for (const auto& p : data.palettes) palettes.push_back(p.texture);
	for (const auto& f : data.faces) faces.push_back(f.id);
	for (const auto& m : data.itemModels) models.push_back(m.model);
	ei::wiki::cut::append(pages, game, data);
	std::printf("{");
	list("figures", data.figures);
	list("palettes", palettes);
	list("faces", faces);
	list("item_models", models);
	list("modelless", data.modelless);
	list("unplaced", data.unplaced);
	list("equipment", data.equipment);
	std::printf("\"overview\":%d}\n", pages.count("cut/overview") ? int(pages.at("cut/overview").related.size()) : -1);
	return 0;
}
