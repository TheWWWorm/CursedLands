#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace ei::wiki {
// The wiki's other-campaign archives, opened read-only while browsing (WikiSource.gd). A copy belongs to the folder it
// was opened from: when the campaign's remembered folder changes (Game files picked another installation), the old
// copy is dropped and the new folder opened (Godot keys its catalog cache by the registered roots, wiki_panel.gd;
// AUD-c8aa3f1: the port kept the first folder's data for the whole process).
template <class Data>
class CampaignCache {
public:
	using Opener = std::function<std::shared_ptr<Data>(const std::string& root)>;
	// The copy for campaign at root: kept if it was opened from root, else opened now (nullptr when it cannot be).
	std::shared_ptr<Data> get(const std::string& campaign, const std::string& root, const Opener& open) {
		auto found = rows.find(campaign);
		if (found != rows.end() && found->second.root == root) return found->second.data;
		if (found != rows.end()) rows.erase(found);
		auto data = open(root);
		if (data) rows[campaign] = {root, data};
		return data;
	}
	// The open copy, whatever its folder (nullptr if none).
	std::shared_ptr<Data> find(const std::string& campaign) const {
		const auto found = rows.find(campaign);
		return found == rows.end() ? nullptr : found->second.data;
	}
	// The campaign's folder is now root: a copy from another folder goes (true when one went).
	bool remember(const std::string& campaign, const std::string& root) {
		const auto found = rows.find(campaign);
		if (found == rows.end() || found->second.root == root) return false;
		rows.erase(found);
		return true;
	}
	void clear() { rows.clear(); }
private:
	struct Row { std::string root; std::shared_ptr<Data> data; };
	std::map<std::string, Row> rows;
};
}
