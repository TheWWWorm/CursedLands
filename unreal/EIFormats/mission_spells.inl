R"ei(-- Trusted driver, kept outside each spell's text-only environment.
local environment, helpers, bindings, world = ...
local spells, casts, modules = {}, {}, {}
local active
local function run(owner, fn, ...)
    if not fn then return true end
    active = owner
    local ok,err = pcall(fn,...)
    active = nil
    helpers.check()
    if not ok then helpers.report(err) end
    return ok
end
local function check(self)
    assert(active and active.view==self,"inactive spell handle")
    return active
end
local function own(state,kind)
    kind=string.lower(kind)
    if kind=="own" then return state.code end
    return kind
end
local function boolean(v) return v~=nil and v~=false and v~=0 end
local function position(p)
    if type(p)=="table" then return nil,p.x or p[1],p.y or p[2],p.z or p[3] end
    return p,nil,nil,nil
end
local function point(x,y,z) return {x=x,y=y,z=z} end
local function lifetime(state,o)
    local ticks=o.lifetime or 0
    state.untilTick=math.max(state.untilTick,state.age+ticks)
    return ticks
end
local methods={}
local function timer(delay,name)
    local ticks=assert(tonumber(delay),"After: number expected")
    assert(type(name)=="string" or type(name)=="number","After: callback name expected")
    return ticks>=1 and math.floor(math.min(ticks,1e9)) or 1,tostring(name)
end
local function schedule(s,delay,name,payload)
    if #s.timers+(s.dueLeft or 0)>=1024 then return false end
    s.timers[#s.timers+1]={at=s.age+delay,name=name,payload=payload}
    return true
end
function methods:Finish() check(self).done=true end
function methods:After(delay,name,payload)
    local s=check(self)
    if s.legacy then
        assert(type(s.script[name])=="function","unknown spell timer")
        delay=math.max(1,assert(math.tointeger(delay)))
    else delay,name=timer(delay,name) end
    assert(schedule(s,delay,name,payload),"too many spell timers")
end
function methods:Missile(o)
    local s=check(self)
    local from,x,y,z=position(o.from or self.caster or self.from)
    local to,u,v,w=position(o.to or self.target or self.point)
    s.serial=s.serial+1
    local handle=world.Missile(s.id,s.serial,from,x,y,z,to,u,v,w,o.effect,o.speed or self.speed,o.size or self.power,o.sound)
    if handle~=nil then s.shots[s.serial]={payload=o.payload,handle=handle} end
    return handle
end
function methods:Release(handle)
    local s=check(self)
    if handle==nil then return false end
    handle=assert(math.tointeger(handle),"integer handle expected")
    if handle<=0 then return false end
    if s.visuals[handle] then
        if not boolean(world.Release(s.id,handle)) then return false end
        s.visuals[handle]=nil
        return true
    end
    for key,shot in pairs(s.shots) do
        if shot.handle==handle then
            if not boolean(world.Release(s.id,handle)) then return false end
            s.shots[key]=nil
            return true
        end
    end
    return false
end
local damageKinds={piercing=true,slashing=true,crushing=true,fire=true,acid=true,lightning=true,general=true}
local function damageArgs(amount,kind,o,cast)
    -- Old checkpoints can contain a host result even for an invalid
    -- damage type. Consume it before applying the new rules to new hooks.
    if active.legacy then
        if o==nil then return amount,kind,false,1 end
        assert(type(o)=="table","damage options must be a table")
        local split=o.split
        if split==nil then split=1 end
        return amount,kind,not not o.noCredit,(assert(tonumber(split),"split: a number expected"))
    end
    amount=assert(tonumber(amount),"Damage: a number expected")
    assert(type(kind)=="string","Damage: a damage type expected")
    kind=string.lower(kind)
    assert(damageKinds[kind],"Damage: no damage type "..kind)
    if o==nil then return amount,kind,false,1 end
    assert(type(o)=="table","damage options must be a table")
    local noCredit=cast and not not o.noCredit
    local split=o.split
    if split==nil then split=1 end
    return amount,kind,noCredit,(assert(tonumber(split),"split: a number expected"))
end
function methods:Damage(unit,amount,kind,o)
    local s=check(self)
    return world.Damage(s.id,unit,damageArgs(amount,kind,o,true))
end
function methods:Heal(unit,amount) return world.Heal(check(self).id,unit,amount) end
function methods:Apply(unit,kind,o)
    local s=check(self)
    if o==nil then o={} end
    assert(type(o)=="table","Apply expects an options table")
    local function field(key,default)
        if o[key]==nil then return default end
        return (assert(tonumber(o[key]),key..": a number expected"))
    end
    local function integer(value,default)
        if not (value>-2147483648 and value<2147483648) then return default end
        return (math.modf(value))
    end
    -- BuffRecord stores a byte. An explicit power is already in sixteenths.
    local power=math.modf(s.power*16)%256
    power=math.max(0,math.min(255,integer(field("power",power),power)))
    local ticks=integer(field("ticks",s.duration),s.duration)
    local result=world.Apply(s.id,unit,own(s,kind),ticks,field("value",s.damage),
                             power/16,field("strength",s.radius))
    assert(result~=-1,"unknown spell: "..kind)
end
local function matched(self,unit,kind,call)
    local s=check(self)
    local count=call(s.id,unit,own(s,kind))
    assert(count>=0,"unknown spell: "..kind)
    return math.tointeger(count)
end
function methods:Remove(unit,kind) return matched(self,unit,kind,world.Remove) end
function methods:Has(unit,kind) return matched(self,unit,kind,world.Has)>0 end
function methods:CanAffect(unit) return boolean(world.CanAffect(check(self).id,unit)) end
local function number(v,default)
    if v==nil and default~=nil then return default end
    local value=assert(tonumber(v),"number expected")
    return value
end
for _,name in ipairs({"IsUnit","IsDead","IsHurt"}) do
    methods[name]=function(self,object)
        local s=check(self)
        if object==nil then return false end
        assert(type(object)=="userdata","object expected")
        return boolean(world[name](s.id,object))
    end
end
local function objectPoint(self,object,...)
    local s=check(self)
    assert(type(object)=="userdata","object expected")
    local x=world.Coordinate(s.id,object,1,...)
    assert(x~=nil,"object is gone")
    return point(x,world.Coordinate(s.id,object,2,...),world.Coordinate(s.id,object,3,...))
end
function methods:Position(object) return objectPoint(self,object) end
function methods:Eye(object) return objectPoint(self,object,"eye") end
function methods:HitPoint(object) return objectPoint(self,object,"hit") end
local function location(self,p)
    if type(p)=="userdata" then return methods.Position(self,p) end
    assert(type(p)=="table","point or object expected")
    return point(number(p.x,0),number(p.y,0),number(p.z,0))
end
local function int32(value,minimum)
    local v=assert(math.tointeger(value),"integer expected")
    return math.max(minimum,math.min(v,2147483647))
end
function methods:Noise(at,loudness,delay)
    local s=check(self)
    local p=location(self,at)
    world.Noise(s.id,p.x,p.y,p.z,number(loudness),delay==nil and 26 or int32(delay,0))
end
function methods:Wake(at,radius)
    local s=check(self)
    local p=location(self,at)
    world.Wake(s.id,p.x,p.y,p.z,number(radius))
end
function methods:Reveal(unit)
    local s=check(self)
    if unit then world.Reveal(s.id,unit) end
end
function methods:Vision(seer,observer,o)
    local s=check(self)
    o=o or {}
    assert(seer and observer and type(o)=="table","Vision expects two units and options")
    local ticks=math.max(0,assert(math.tointeger(o.lifetime or 0)))
    local handle=assert(world.Vision(s.id,seer,observer,ticks),"Vision expects two units")
    s.visuals[handle]=ticks>0 and s.age+ticks or 0
    return handle
end
function methods:Notice(unit,at,level)
    local s=check(self)
    assert(unit==nil or type(unit)=="userdata","unit expected")
    local p=location(self,at)
    level=int32(level,-2147483648)
    if unit then world.Notice(s.id,unit,p.x,p.y,p.z,level) end
end
-- EI-Rebuild c3ea939bd acks_db.cpp kKindNames and ack_kind.h IsShoutable.
-- MIT notice in CursedLandsUE/Resources/Licenses/MISSION-LUA-LICENSE.txt.
local acknowledgements={}
for i,name in ipairs({
    "selected", "move", "attack", "cast", "loot", "use_object", "steal", "follow", "use_potion", "change_position",
    "big_attack", "no_way_to_attack", "out_of_reach", "cant_change_position", "no_path", "no_mana", "cant_teleport",
    "science_failed", "no_target", "spell_too_complex", "overloaded", "injured", "tame_failed", "kind_17",
    "link_impossible", "link_ended", "link_tame_failed", "stopped", "decided_to_attack", "out_of_stamina",
    "arm_crippled", "leg_crippled", "attacked_in_defence", "wait_for_followers", "steal_failed", "armour_broken",
    "weapon_broken", "armour_worn", "weapon_worn", "shop_yes", "shop_no", "bored", "scenario", "scenario_talking",
    "extra1", "extra2", "aggression", "suspicion", "kill", "rest", "fighting_rest",
}) do acknowledgements[name]=i-1 end
function methods:Shout(unit,name)
    local s=check(self)
    assert(unit==nil or type(unit)=="userdata","unit expected")
    local code=assert(acknowledgements[name],"Shout: unknown acknowledgement")
    if unit and (code<=acknowledgements.bored or code==acknowledgements.kill) then
        world.Shout(s.id,unit,code)
    end
end
function methods:Move(unit,to,o)
    local s=check(self)
    assert(unit==nil or type(unit)=="userdata","unit expected")
    local p=location(self,to)
    if o==nil then o={} end
    assert(type(o)=="table","Move options expected")
    if unit==nil then return false end
    return boolean(world.Move(s.id,unit,p.x,p.y,o.check~=false))
end
function methods:Block(at,o)
    local s=check(self)
    local p=location(self,at)
    assert(type(o)=="table","Block options expected")
    local along=o.along~=nil and location(self,o.along)
    local radius=along and 0 or number(o.radius)
    local a=along or point(0,0,0)
    assert(boolean(world.Block(s.id,p.x,p.y,along and 1 or 0,radius,a.x,a.y,a.z)),"invalid spell footprint")
end
function methods:Unblock()
    return boolean(world.Unblock(check(self).id))
end
function methods:Ground(at,o)
    local s=check(self)
    if o==nil then o={} end
    assert(type(o)=="table","Ground options must be a table")
    local p=location(self,at)
    p.z=world.Ground(s.id,p.x,p.y,not not o.water,number(o.above,0))
    return p
end
function methods:Flight(from,to,speed)
    check(self)
    local a,b=location(self,from),location(self,to)
    local ticks,distance,v,x,y,z=world.Flight(a.x,a.y,b.x,b.y,number(speed,self.speed))
    return {ticks=ticks,distance=distance,speed=v,velocity=point(x,y,z)}
end
function methods:Across(from,to,length)
    check(self)
    local a,b=location(self,from),location(self,to)
    return point(world.Across(a.x,a.y,b.x,b.y,number(length)))
end
local function searchPosition(p)
    if type(p)=="userdata" then return p end
    assert(type(p)=="table","FindUnits expects a point or object")
    local function coord(v)
        if v==nil then return 0 end
        return assert(tonumber(v),"FindUnits expects numeric coordinates")
    end
    return nil,coord(p.x or p[1]),coord(p.y or p[2]),coord(p.z or p[3])
end
function methods:FindUnits(at,radius,f)
    local s=check(self)
    local unit,x,y,z=searchPosition(at)
    radius=assert(tonumber(radius),"FindUnits expects a radius")
    if f==nil then f={} end
    assert(type(f)=="table","FindUnits expects a filter table")
    local friends=f.friends
    if friends==nil then friends=f.allies end
    local along=f.along
    local dir,dx,dy,dz
    if along~=nil then dir,dx,dy,dz=searchPosition(along) end
    local group=world.FindUnits(s.id,unit,x,y,z,radius,not not f.enemies,not not f.alive,
                                not not f.sight,not not f.affect,not not friends,not not f.area,
                                not not f.unsorted,along~=nil,dir,dx,dy,dz)
    local units={}
    local exclude=type(f.exclude)=="table" and f.exclude
    for i=1,#group do
        local u=group[i]
        if not exclude or not rawget(exclude,bindings.GetObjectID(u)) then units[#units+1]=u end
    end
    return units
end
)ei"
R"ei(function methods:Bolt(from,to,o)
    local s=check(self)
    o=o or {}
    local a,x,y,z=position(from)
    local b,u,v,w=position(to)
    local ticks=math.max(0,assert(math.tointeger(o.lifetime or 0)))
    local handle=world.Bolt(s.id,a,x,y,z,b,u,v,w,o.width or 5*self.power,ticks,o.demon or false)
    if handle==nil then
        -- A pre-handle transcript recorded nil but still delayed idle completion.
        lifetime(s,o)
    else
        s.visuals[handle]=ticks>0 and s.age+ticks or 0
    end
    return handle
end
function methods:Light(at,o)
    local s=check(self)
    o=o or {}
    assert(at~=nil and type(o)=="table","Light expects position and options")
    local unit,x,y,z=position(at)
    local c=o.color
    assert(c==nil or type(c)=="table","color table expected")
    local _,vx,vy,vz=position(o.velocity or {0,0,o.rise or 0})
    local ticks=math.max(0,assert(math.tointeger(o.lifetime or 0)))
    local handle=world.Light(s.id,unit,x or 0,y or 0,z or 0,c~=nil,c and c[1] or 0,c and c[2] or 0,
                             c and c[3] or 0,o.range,vx or 0,vy or 0,vz or 0,ticks)
    if handle then s.visuals[handle]=ticks>0 and s.age+ticks or 0 end
    return handle
end
function methods:Effect(name,o)
    local s=check(self)
    o=o or {}
    assert(type(name)=="string" and type(o)=="table","Effect expects a name and options")
    local at,x,y,z=position(o.at or (o.attach and {} or self.point))
    local _,vx,vy,vz=position(o.velocity)
    local ticks=math.max(0,assert(math.tointeger(o.lifetime or 0)))
    local handle=world.Effect(s.id,name,o.attach,x or 0,y or 0,z or 0,o.size or 1,ticks,
                              o.alpha or 1,o.param or 1,vx or 0,vy or 0,vz or 0,not not o.free,at or 0)
    if handle==nil then
        -- Older transcripts and packages without the visual still retain the cast's delay.
        if not o.free then lifetime(s,o) end
    elseif not o.free then
        s.visuals[handle]=ticks>0 and s.age+ticks or 0
    end
    return handle
end
function methods:SetInput(handle,input,value)
    local s=check(self)
    handle=assert(math.tointeger(handle),"integer handle expected")
    assert(type(input)=="string","input name expected")
    if not s.visuals[handle] then return false end
    if type(value)=="table" then
        local _,x,y,z=position(value)
        return boolean(world.SetInput(s.id,handle,input,x or 0,y or 0,z or 0))
    end
    if type(value)=="boolean" then value=value and 1 or 0 end
    assert(type(value)=="number" or type(value)=="string","input value expected")
    return boolean(world.SetInput(s.id,handle,input,value))
end
function methods:Fire(handle,event)
    local s=check(self)
    handle=assert(math.tointeger(handle),"integer handle expected")
    assert(type(event)=="string","event name expected")
    return s.visuals[handle]~=nil and boolean(world.Fire(s.id,handle,event))
end
function methods:SetVelocity(handle,velocity)
    local s=check(self)
    handle=assert(math.tointeger(handle),"integer handle expected")
    assert(type(velocity)=="table","velocity point expected")
    if not s.visuals[handle] then
        local pending=false
        for _,shot in pairs(s.shots) do
            if shot.handle==handle then pending=true break end
        end
        if not pending then return false end
    end
    local _,x,y,z=position(velocity)
    return boolean(world.SetVelocity(s.id,handle,x or 0,y or 0,z or 0))
end
function methods:Sound(name,at,volume,hearing)
    local s=check(self)
    local a,x,y,z=position(at or self.point)
    if type(volume)=="table" then
        local o=volume
        volume,hearing=o.volume,o.hearing
        if o.velocity then
            local _,vx,vy,vz=position(o.velocity)
            world.Sound(s.id,name,a,x,y,z,volume or 10,hearing or 50,vx or 0,vy or 0,vz or 0)
            return
        end
    end
    world.Sound(s.id,name,a,x,y,z,volume or 10,hearing or 50)
end
function methods:SoundLoop(at,loop,o)
    local s=check(self)
    o=o or {}
    assert(at~=nil and type(o)=="table","SoundLoop expects position and options")
    if type(loop)=="string" then loop={loop} end
    assert(type(loop)=="table" and (o.first==nil or type(o.first)=="string"),"sound names expected")
    local count=rawlen(loop)
    assert(count>=1 and count<=32,"SoundLoop expects 1 to 32 clips")
    local names={}
    for i=1,count do
        names[i]=rawget(loop,i)
        assert(type(names[i])=="string","sound name expected")
    end
    local unit,x,y,z=position(at)
    local _,vx,vy,vz=position(o.velocity or {0,0,0})
    local ticks=math.max(0,assert(math.tointeger(o.lifetime or 0)))
    local handle=world.SoundLoop(s.id,unit,x or 0,y or 0,z or 0,o.first or "",o.volume or 10,o.hearing or 50,
                                 vx or 0,vy or 0,vz or 0,ticks,table.unpack(names))
    if handle then s.visuals[handle]=ticks>0 and s.age+ticks or 0 end
    return handle
end
local function finish(s,reason)
    casts[s.id]=nil
    run(s,s.script.OnEnd,s.view,reason)
    world.End(s.id,reason)
end
local function pendingVisual(s)
    for _,untilTick in pairs(s.visuals) do
        if untilTick>s.age then return true end
    end
    return false
end
local function settle(s,ok)
    if not ok then finish(s,"error")
    elseif s.done then finish(s,"finished")
    elseif s.limit>0 and s.age>=s.limit then finish(s,"limit")
    elseif not s.script.OnTick and #s.timers==0 and not next(s.shots) and not pendingVisual(s) and s.untilTick<=s.age then finish(s,"idle") end
end
-- CL-892. Casts keep separate interpreters and replay logs. A global bound to a
-- live cast can give a different spell just these two operations. The receiver
-- records the signal on its own clock. Replaying a sender never delivers it twice.
local driver={casts=casts}
local linked,refs=false,{}
function driver.link() linked=true end

-- Copy small plain payloads through the existing script-value boundary. The
-- caller's table, functions, metatables and private environment stay local.
local function encode(payload)
    local args,bytes={},0
    local function add(v,depth)
        assert(depth<=8,"After: nested or cyclic payload")
        local kind=type(v)
        if kind=="table" then
            assert(getmetatable(v)==nil,"After: plain payload expected")
            args[#args+1]="{"
            for k,value in next,v do
                add(k,depth+1)
                add(value,depth+1)
            end
            args[#args+1]="}"
        elseif kind=="string" then
            bytes=bytes+#v
            assert(bytes<=65536,"After: payload too large")
            args[#args+1]="s"..v
        elseif kind=="number" then
            args[#args+1]=math.type(v)=="integer" and "i"..string.pack("j",v) or "d"..string.pack("n",v)
        elseif kind=="boolean" then args[#args+1]=v and "t" or "f"
        elseif kind=="userdata" then args[#args+1]=v
        else error("After: unsupported payload") end
        assert(#args<=60,"After: payload too large")
    end
    if payload~=nil then add(payload,1) end
    return table.unpack(args)
end
local function decode(args)
    local pos=0
    local function read()
        pos=pos+1
        local v=args[pos]
        if type(v)~="string" then return v end
        if v=="{" then
            local t={}
            while pos<#args and args[pos+1]~="}" do
                local k=read()
                t[k]=read()
            end
            pos=pos+1
            return t
        end
        if v=="t" or v=="f" then return v=="t" end
        local tag=v:sub(1,1)
        if tag=="s" then return v:sub(2) end
        return (string.unpack(tag=="i" and "j" or "n",v,2))
    end
    return read()
end
local function namedCast(_,key)
    if not active or active.stats or type(key)~="string" or #key>256 then return end
    local id=world.CastRef(key)
    if not id or id<=0 then return end
    if not refs[id] then
        local ref={}
        function ref:Finish()
            assert(active and self==ref and boolean(world.CastSignal(id)),"inactive spell handle")
        end
        function ref:After(delay,name,payload)
            delay,name=timer(delay,name)
            assert(#name<=512,"After: callback name too long")
            assert(active and self==ref and boolean(world.CastSignal(id,tostring(delay),name,encode(payload))),
                "inactive spell handle or timer limit")
        end
        refs[id]=ref
    end
    return refs[id]
end
function driver.signal(id,delay,name,...)
    local s=casts[id]
    if not s or s.done then return false end
    if delay then return schedule(s,tonumber(delay),name,decode({...})) end
    s.done=true
    return true
end
local function module(code,source)
    local env=environment(helpers,bindings)
    -- Only new transcripts contain link. Old saves must consume exactly the
    -- same world observations, including missing globals which used to be nil.
    if linked then setmetatable(env,{__index=namedCast,__metatable=false}) end
    modules[code]=env
    local chunk=assert(load(source,code,"t",env))
    local hooks=chunk()
    assert(type(hooks)=="table","spell must return its hooks")
    return hooks
end
function driver.load(code,source)
    if not next(spells) then spells[code]=module(code,source) return end
    -- A failed secondary module leaves the parent cast and its pending callbacks intact.
    local ok,hooks=pcall(module,code,source)
    helpers.check()
    if not ok then helpers.report(hooks) hooks={} end
    spells[code]=hooks
end
local function begin(legacy,code,id,caster,target,damage,duration,count,radius,power,speed,limit,range,mana,school,
                     x,y,z,u,v,w,areaPower,lightRange,lightRise,silent)
    local script=assert(spells[code],"unknown spell")
    assert(not casts[id],"duplicate cast")
    local view=setmetatable({code=code,id=id,caster=caster,target=target,damage=damage,duration=duration,
        targetCount=count,radius=radius,power=power,speed=speed,range=range,mana=mana,school=school,
        from=point(x,y,z),point=point(u,v,w),areaPower=areaPower,lightRange=lightRange,lightRise=lightRise,
        silent=boolean(silent),tick=0,data={}},{__index=methods,__metatable=false})
    local s={legacy=legacy,script=script,env=modules[code],view=view,code=code,id=id,age=0,serial=0,shots={},visuals={},timers={},untilTick=0,
        power=power,duration=duration,radius=radius,damage=damage,
        limit=limit or (script.OnTick and duration>0 and duration or math.max(600,duration))}
    casts[id]=s
    settle(s,run(s,script.OnCast,view))
end
function driver.cast(...) begin(true,...) end
function driver.begin(...) begin(false,...) end
function driver.hit(id,key,victim,x,y,z)
    local s=casts[id]
    if not s or s.done or not s.shots[key] then return end
    local shot=s.shots[key]
    s.shots[key]=nil
    local ok=run(s,s.script.OnHit,s.view,victim,shot.payload,point(x,y,z))
    -- Historical transcripts include standalone hits after the step.
    -- For a batch, defer the idle and lifetime checks until after OnTick.
    if not s.advancing or not ok or s.done then settle(s,ok) end
end
function driver.advance(id,caster,target)
    local s=casts[id]
    if not s then return end
    s.age=s.age+1
    for handle,untilTick in pairs(s.visuals) do
        if untilTick>0 and untilTick<=s.age then s.visuals[handle]=nil end
    end
    s.view.tick,s.view.caster,s.view.target=s.age,caster,target
    s.advancing=true
end
function driver.step(id,caster,target)
    local s=casts[id]
    if not s then return end
    if not s.advancing then driver.advance(id,caster,target) end
    s.advancing=nil
    if s.done then settle(s,true) return end
    local ok=true
    if s.legacy then
        -- Pre-change checkpoints interleaved nested timers with survivors.
        local pending=s.timers
        s.timers={}
        for _,timer in ipairs(pending) do
            if timer.at>s.age then s.timers[#s.timers+1]=timer
            else
                ok=run(s,s.script[timer.name],s.view,timer.payload)
                if not ok or s.done then break end
            end
        end
    elseif #s.timers>0 then
        -- A step advances exactly one tick. Partition in registration
        -- order before callbacks can append to the surviving timers.
        local due={}
        local keep=0
        for _,timer in ipairs(s.timers) do
            if timer.at<=s.age then due[#due+1]=timer
            else keep=keep+1 s.timers[keep]=timer end
        end
        for i=#s.timers,keep+1,-1 do s.timers[i]=nil end
        for i,timer in ipairs(due) do
            s.dueLeft=#due-i
            local callback=s.script[timer.name]
            if type(callback)~="function" then
                helpers.report(s.code..": no function "..timer.name.." for a timer")
                ok=false
                break
            end
            ok=run(s,callback,s.view,timer.payload)
            if not ok or s.done then break end
        end
    end
    if ok and not s.done then ok=run(s,s.script.OnTick,s.view) end
    settle(s,ok)
end
local effectMethods={}
function effectMethods:Damage(amount,kind,o)
    local s=check(self)
    return world.EffectDamage(s.id,s.unit,damageArgs(amount,kind,o,false))
end
function effectMethods:Heal(amount)
    local s=check(self)
    local value=assert(tonumber(amount),"Heal: a number expected")
    return world.Heal(s.id,s.unit,value)
end
function effectMethods:Remove()
    local s=check(self)
    return boolean(world.EffectRemove(s.id,s.unit))
end
-- EffectStat names are case-sensitive. Validate here so Lua can catch mistakes
-- before the host sees any of this hook's changes.
local statKeys={}
for key in string.gmatch([[
    FireProtection LightningProtection AcidProtection Sight DaySight NearSense
    SightConspicuity HearingConspicuity NearConspicuity SmellConspicuity Haste Might
    Frailty Regeneration Girth Size Stunned NoCasting Strength Dexterity Intelligence
    MaxHitPoints MaxMana HitPointRegen ManaRegen PiercingProtection SlashingProtection
    CrushingProtection GeneralProtection Hearing Smell Attack Defence Damage Speed
    MeleeSkill ArcherySkill ElementalSkill SenseSkill AstralSkill Science Taming
]],"%S+") do statKeys[key]=true end
local stats={}
for _,name in ipairs({"Add","Subtract","Larger","Multiply"}) do
    stats[name]=function(self,key,value)
        assert(active and active.stats==self,"inactive stats")
        assert(statKeys[key],"unknown effect stat")
        local amount=assert(tonumber(value),"stat value must be a number")
        active.ops[#active.ops+1]={name,key,amount}
    end
end
local function effect(legacy,hook,code,id,unit,ticks,value,reason,power,radius,caster)
    local script=assert(spells[code],"unknown effect")
    local view={kind=code:lower(),value=value}
    local s={legacy=legacy,view=view,id=id,unit=unit}
    if hook=="OnStats" then
        s.stats=setmetatable({},{__index=stats,__metatable=false})
        s.ops={}
        if run(s,script.OnStats,view,s.stats) then
            for _,op in ipairs(s.ops) do world.Stat(id,op[1],op[2],op[3]) end
        end
    elseif hook=="OnEffectApplied" or hook=="OnEffectEnded" or hook=="OnEffectTick" then
        view.code,view.unit,view.ticks,view.power,view.radius,view.caster=code,unit,ticks,power,radius,caster
        setmetatable(view,{__index=effectMethods,__metatable=false})
        if hook=="OnEffectEnded" then run(s,script[hook],view,unit,reason)
        else run(s,script[hook],view,unit) end
    else error("unknown effect hook") end
end
function driver.effect(...) effect(true,...) end
function driver.invoke(...) effect(false,...) end
return driver
)ei"
