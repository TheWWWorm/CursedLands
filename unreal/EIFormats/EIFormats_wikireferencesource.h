#pragma once
#include "EIFormats.h"

namespace ei::wiki {
// WikiSource.load_installed merges only absent quest prototypes into an owned
// reference snapshot. Primary mod/campaign rows, indices and gameplay DB stay intact.
std::shared_ptr<Database> referenceDatabase(const std::shared_ptr<Database>& primary, const Database& fallback);
// Borrows primary text lifetime, owns optional LMP text/archive and DB snapshot.
// Resolves every archive against Source.root; base/LiA never share a cache.
std::unique_ptr<GameData> referenceSource(const GameData& source, GameData::TextFilter filter = {});
}
