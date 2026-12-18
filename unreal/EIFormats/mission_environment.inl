R"ei(-- Build a mission environment whose traversal order survives saves and process changes.
local host, bindings, cosmetic = ...
local env = {}
local function subset(t,names)
    local result = {}
    for key in names:gmatch("%S+") do result[key]=t[key] end
    return result
end
local rank = {number=1,string=2,boolean=3}
local function before(a,b)
    local ak,bk = type(a),type(b)
    if ak~=bk then return (rank[ak] or 4)<(rank[bk] or 4) end
    if ak=="boolean" then return not a and b end
    if ak=="string" then
        for i=1,math.min(#a,#b) do
            local x,y=a:byte(i),b:byte(i)
            if x~=y then return x<y end
        end
        return #a<#b
    end
    return ak=="number" and a<b
end
env=subset(_G,"_VERSION assert error ipairs next select type tonumber rawequal rawget rawlen rawset")
-- Only script tables may expose metatables. Finalizers could run outside a metered call.
function env.getmetatable(t)
    if type(t)=="table" then return getmetatable(t) end
    return nil
end
function env.setmetatable(t,mt)
    if mt~=nil and rawget(mt,"__gc")~=nil then error("Mission finalizers disabled") end
    return setmetatable(t,mt)
end
function env.pairs(t)
    local mt=type(t)=="table" and getmetatable(t)
    if type(mt)=="table" and mt.__pairs then return mt.__pairs(t) end
    local keys={}
    for k in next,t do
        keys[#keys+1]=k
    end
    table.sort(keys,before)
    local i=0
    return function(state)
        i=i+1
        local k=keys[i]
        if k==nil then return nil end
        return k,state[k]
    end,t,nil
end
function env.tostring(value)
    local kind=type(value)
    if kind=="thread" or kind=="table" or kind=="function" then return kind end
    if kind=="userdata" then return host.describe(value) end
    return tostring(value)
end
function env.print(...)
    local text={}
    for i=1,select("#",...) do text[i]=env.tostring(select(i,...)) end
    host.print(table.concat(text,"\t"))
end
env.math=subset(math,"abs acos asin atan ceil cos deg exp floor fmod huge log max maxinteger min mininteger modf pi rad sin sqrt tan tointeger type ult")
env.string=subset(string,"byte char dump find format gmatch gsub len lower match pack packsize rep reverse sub unpack upper")
env.table=subset(table,"concat insert move pack remove sort unpack")
env.utf8=subset(utf8,"char charpattern codepoint codes len offset")
local function start(f)
    local co=coroutine.create(f)
    host.meter(co)
    return co
end
local function check(ok,...)
    host.check()
    return ok,...
end
env.coroutine=subset(coroutine,"running status yield isyieldable")
env.coroutine.create=start
env.coroutine.resume=function(...) return check(coroutine.resume(...)) end
env.coroutine.wrap=function(f)
    local co=start(f)
    return function(...)
        local function result(ok,...)
            host.check()
            if not ok then error((...),2) end
            return ...
        end
        return result(coroutine.resume(co,...))
    end
end
env.pcall=function(...) return check(pcall(...)) end
env.xpcall=function(...) return check(xpcall(...)) end
env.load=function(text,name,mode,...)
    local target=env
    if select("#",...)>0 then target=... end
    if type(text)=="function" then
        local reader,remaining=text,1048576
        text=function()
            local chunk=reader()
            if type(chunk)=="number" then chunk=tostring(chunk) end
            if type(chunk)=="string" then
                remaining=remaining-#chunk
                if remaining<0 then error("Mission source too large") end
            end
            return chunk
        end
    elseif type(text)~="string" or #text>1048576 then error("Expected Lua source text") end
    return check(load(text,name,"t",target))
end
env._G=env
if cosmetic then return env end
for key,fn in pairs(bindings) do env[key]=fn end
-- Rebirth text functions count UTF-8 characters, including the original game's Cyrillic text.
function env.StringLength(s) return assert(utf8.len(s)) end
function env.StringContains(s,part) return s:find(part,1,true) and 1 or 0 end
function env.StringConcat(...) return table.concat({...}):match("^[^%z]*") end
local function float32(n)
    if type(n)~="number" then error("number expected",3) end
    return (string.unpack("f",string.pack("f",n)))
end
local function int(n)
    n=float32(n)
    return n<0 and math.ceil(n) or math.floor(n)
end
function env.StringMid(s,first,count)
    local n=assert(utf8.len(s))
    if n==0 then return "" end
    first,count=int(first),int(count)
    if first<0 then first=n+first+1 end
    first=math.max(1,math.min(first,n))
    if count<0 then return "" end
    local last=count==0 and n+1 or math.min(n+1,first+count)
    return s:sub(utf8.offset(s,first),utf8.offset(s,last)-1)
end
function env.FloatToString(v,digits)
    local d=math.max(0,math.min(8,int(digits or 3)))
    local s=string.format("%."..d.."f",float32(v))
    local n=#s
    while n>1 and s:sub(n,n)=="0" do n=n-1 end
    if s:sub(n,n)=="." then n=n-1 end
    return s:sub(1,n)
end
local small,capital={},{}
local function letter(a,b) small[a]=b capital[b]=a end
for i=65,90 do letter(i,i+32) end
for i=192,222 do if i~=215 then letter(i,i+32) end end
for i=0x410,0x42f do letter(i,i+32) end
for i=0x400,0x40f do letter(i,i+80) end
letter(0x490,0x491)
letter(0x152,0x153)
letter(0x160,0x161)
letter(0x17d,0x17e)
letter(0x178,0xff)
local function convert(s,map)
    local out={}
    for _,c in utf8.codes(s) do out[#out+1]=utf8.char(map[c] or c) end
    return table.concat(out)
end
function env.StringUpper(s) return convert(s,capital) end
function env.StringLower(s) return convert(s,small) end
return env
)ei"
