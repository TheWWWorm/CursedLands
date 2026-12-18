R"ei(-- Mission scheduler. Only the returned driver holds the run lists and host callbacks.
local env, host = ...
local pack, unpack = table.pack, table.unpack
local create, resume, yield, status = coroutine.create, coroutine.resume, coroutine.yield, coroutine.status
local floor = math.floor
local worlds, types, runs, watchers = {}, {}, {}, {}
local current, owner
local function number(v)
    local f = floor(v)
    if v-f > 0.5 or (v-f == 0.5 and f%2 ~= 0) then f=f+1 end
    return f
end
local function read(v)
    if type(v) == "function" then return v() end
    return v
end
local function holds(v) return v and v ~= 0 end
local function empty(kind)
    if kind == "object" then return nil end
    if kind == "group" then return host.group() end
    if kind == "string" then return "" end
    if kind == "float" then return 0.0 end
    error("Unknown global type")
end
function env.GlobalVars(names)
    for name,kind in env.pairs(names) do
        types[name],env[name] = kind,empty(kind)
    end
end
function env.Sleep(n)
    local start = current.tick
    while current.tick-start < number(read(n)) do yield() end
end
function env.WaitSegment(n)
    while current.tick < number(read(n)) do yield() end
end
function env.SleepUntil(test)
    while not holds(read(test)) do yield() end
end
function env.SleepUntilIdle(unit)
    while holds(host.busy(read(unit))) do yield() end
end
function env.KillScript()
    if owner then owner.dead = true end
end
local function arguments(op,...)
    local counter,group,test,body = ...
    local named = type(counter)=="string"
    local count = (named and 3 or 2) + (op=="ForEachIf" and 1 or 0)
    assert(select("#",...)==count,op..": wrong argument count")
    if not named then counter,group,test,body = nil,counter,group,test
    elseif types[counter]~="object" then error("Expected object counter "..counter) end
    host.size(group) -- Check the group even for constant Any and Every.
    if op=="ForEach" then body,test=test,1 end
    assert(type(test)=="number" or type(test)=="function",op..": invalid condition")
    if op=="ForEach" or op=="ForEachIf" then
        assert(type(body)=="function",op..": expected a function")
    end
    return counter,group,test,body
end
local function condition(test,obj)
    if type(test)=="number" then return test end
    local v=test(obj)
    if type(v)=="boolean" then return v and 1 or 0 end
    assert(type(v)=="number","Expected a number or boolean from condition")
    return v
end
local function member(counter,group,i)
    local obj = host.at(group,i)
    if counter then env[counter] = obj end
    return obj
end
local function foreach(filtered,...)
    local counter,group,test,body = arguments(filtered and "ForEachIf" or "ForEach",...)
    for i=host.size(group),1,-1 do
        local obj = member(counter,group,i)
        if condition(test,obj)~=0 then
            -- A wait ends this member's body. It does not suspend the outer loop.
            local thread=create(body)
            host.meter(thread)
            -- RunBody starts its own segment and restores the enclosing clock even on error.
            local outer=current
            current={tick=1}
            local ok,err=resume(thread,obj)
            current=outer
            if not ok then error(err) end
        end
    end
end
function env.ForEach(...) foreach(false,...) end
function env.ForEachIf(...) foreach(true,...) end
local function aggregate(op,...)
    local counter,group,test = arguments(op,...)
    if type(test)=="number" then
        if op=="Sum" then return host.size(group)*test end
        if op=="Any" then return test~=0 and 1 or 0 end
        return test
    end
    local i,total=1,0
    while i<=host.size(group) do
        local v=condition(test,member(counter,group,i))
        if op=="Any" and holds(v) then return 1 end
        if op=="Every" and not holds(v) then return 0 end
        if op=="Sum" then total=total+v end
        i=i+1
    end
    if op=="Every" then return 1 end
    return total
end
for _,op in ipairs({"Any","Every","Sum"}) do
    env[op]=function(...) return aggregate(op,...) end
end
local function copy(args)
    local values = {n=args.n}
    for i=1,args.n do values[i] = host.copy(args[i]) end
    return values
end
local function start(rules,...)
    if #watchers >= 8192 then error("Too many mission instances") end
    watchers[#watchers+1] = {rules=rules, args=copy(pack(...))}
end
function env.Script(rules)
    for i,r in ipairs(rules) do
        if type(r) ~= "table" or (r.condition ~= nil and type(r.condition) ~= "function")
            or (r.action ~= nil and type(r.action) ~= "function") then error("Invalid rule "..i) end
    end
    return setmetatable(rules,{__call=start, __metatable=false})
end
local function queue(fn,args)
    if #runs >= 8192 then error("Too many mission threads") end
    local run = {thread=create(fn), tick=0, args=args}
    host.meter(run.thread)
    runs[#runs+1] = run
    return run
end
local function step(run,instance)
    current,owner = run,instance
    run.tick = run.tick+1
    local ok,err
    if run.args then
        ok,err = resume(run.thread,unpack(run.args,1,run.args.n))
        run.args = nil
    else
        ok,err = resume(run.thread)
    end
    current,owner = nil,nil
    if not ok then host.report(err) end
end
local function tick()
    if types.Heroes=="group" then env.Heroes=host.heroes() end
    for i=#runs,1,-1 do
        local run = runs[i]
        if status(run.thread) == "dead" then table.remove(runs,i) else step(run) end
    end
    -- A waiting run's starts are visible here. A rule's starts wait until the next tick.
    for i=#watchers,1,-1 do
        local w = watchers[i]
        for _,rule in ipairs(w.rules) do
            if w.dead then break end
            local ok,value = true,true
            if rule.condition then
                ok,value = pcall(rule.condition,unpack(w.args,1,w.args.n))
                if not ok then host.report(value) end
            end
            if ok and holds(value) and rule.action then step(queue(rule.action,copy(w.args)),w) end
        end
        if w.dead then table.remove(watchers,i) end
    end
end
local function world()
    local fn = env.WorldScript
    env.WorldScript = nil
    if fn then
        worlds[#worlds+1] = fn
        queue(fn)
    end
end
local function reset()
    runs,watchers = {},{}
    for name,kind in env.pairs(types) do env[name] = empty(kind) end
    for _,fn in ipairs(worlds) do queue(fn) end
end
local function event(name,...)
    local alias=name:gsub("[^a-zA-Z0-9_]","_")
    if alias:match("^%d") then alias="_"..alias end
    local f=env[name] or env[alias]
    if type(f)=="function" then queue(f,pack(...))
    elseif type(f)=="table" then f(...) end
end
return {world=world, tick=tick, reset=reset, event=event}
)ei"
