#pragma once
#include "EIScript.h"
#include <functional>

#ifndef EI_MISSION_API
#ifdef EILUA_API
#include "HAL/Platform.h"
#define EI_MISSION_API EILUA_API
#else
#define EI_MISSION_API
#endif
#endif

namespace ei::missionlua {
using script::Value;
using Dispatch = std::function<Value(const std::string &, const std::vector<Value> &)>;
using Diagnostic = std::function<void(const std::string &)>;

// One state per zone. The bindings pass only script values across the engine boundary.
class EI_MISSION_API Runtime {
  public:
	Runtime(Dispatch call, Diagnostic report);
	~Runtime();
	Runtime(const Runtime &) = delete;
	Runtime &operator=(const Runtime &) = delete;
	bool load(const std::string &file, const std::string &source);
	// The spell driver runs synchronously. A hit returns the cast and missile
	// keys supplied to ~spell.Missile. Only the authority advances casts.
	bool loadSpell(const std::string &code, const std::string &source);
	// Foreign effects share the cast VM, including any module locals rebuilt by replay.
	bool ensureSpell(const std::string &code, const std::string &source);
	bool spell(const std::string &operation, const std::vector<Value> &args);
	// Only the named live cast is visible outside its interpreter. The engine routes
	// After and Finish to its owner without sharing any mutable Lua environment.
	bool exportsCast(int id, const std::string &name) const;
	bool tick();
	bool reset();
	bool event(const std::string &name, const std::vector<Value> &args);
	Value global(const std::string &name) const;
	std::string checkpoint() const;
	bool restore(const std::string &data);

  private:
	struct State;
	std::unique_ptr<State> state;
};
} // namespace ei::missionlua
