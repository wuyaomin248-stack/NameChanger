-- SPDX-License-Identifier: AGPL-3.0-only
-- The game's own request owns the name update; this script never writes player data.
local function quote(s)
    return '"'..s:gsub('[%z\1-\31\\"]',function(c)
        if c=='"' then return '\\"' end
        if c=='\\' then return '\\\\' end
        return string.format('\\u%04x',string.byte(c))
    end)..'"'
end
local function encode(r)
    return '{"schema":1,"name":'..quote(r.name or '')..',"identity":'..quote(r.identity or '')..
        ',"desired":'..quote(r.desired or '')..',"state":'..quote(r.state)..
        ',"code":'..tostring(r.code or 0)..',"error":'..quote(r.error or '')..'}'
end
local ok,result=pcall(function()
    local W=CS.Lens.Gameplay.Modules.Azur.AzurWorld
    local manager=assert(W.playerMgr,'player manager unavailable')
    assert(manager:GetType().FullName=='Azur.Gameplay.PlayerModule.PlayerManager','player manager type changed')
    local flags=CS.System.Enum.Parse(typeof(CS.System.Reflection.BindingFlags),'Instance, Public, NonPublic')
    local function field(owner,name,want)
        local f=assert(owner:GetType():GetField(name,flags),'missing field: '..name)
        assert(f.FieldType.FullName==want,'field type changed: '..name)
        return f:GetValue(owner)
    end
    local prop=assert(manager:GetType():GetProperty('myPlayerData',flags),'player data unavailable')
    assert(prop.PropertyType.FullName=='Azur.Gameplay.PlayerModule.MyPlayerData','player data type changed')
    local data=assert(prop:GetValue(manager,nil),'enter the game world first')
    local info=assert(field(data,'baseInfoData','Azur.Gameplay.PlayerModule.PlayerInfoData'),'player info unavailable')
    local name=field(info,'playerName','System.String')
    local id=tonumber(field(info,'id','System.UInt32'))
    local zone=tonumber(field(info,'zoneId','System.Int32'))
    assert(type(name)=='string' and #name>0 and #name<=256 and id and id>0 and zone,'player identity unavailable')
    local identity=string.format('%d:%d',zone,id)
    local key='__cabbird_name_changer_request_v1'
    local request=rawget(_G,key)
    if request and request.identity~=identity then
        rawset(_G,key,nil)
        return encode({name=name,identity=identity,state='changed'})
    end
    if operation=='submit' then
        if expected_identity~=identity then
            return encode({name=name,identity=identity,state='changed'})
        end
        -- Preserve outstanding requests across hot reloads; no native callback survives unload.
        if not request or (request.state~='pending' and request.state~='sync') then
            assert(type(desired_name)=='string' and #desired_name>0 and #desired_name<=256 and
                not desired_name:find('[%z\1-\31\127<>]') and desired_name:find('%S'),'invalid name input')
            assert(desired_name~=name,'name is unchanged')
            local methods=manager:GetType():GetMethods(flags)
            local found=0
            for i=0,methods.Length-1 do
                local m=methods[i]
                if m.Name=='ReqChangePlayerName' then
                    local p=m:GetParameters()
                    if not m.IsStatic and m.ReturnType.FullName=='System.Void' and p.Length==2 and
                        p[0].ParameterType.FullName=='System.String' and
                        p[1].ParameterType.FullName=='Azur.Gameplay.Core.Net.OnNetMsgCallback' then found=found+1 end
                end
            end
            assert(found==1,'rename method signature changed')
            request={identity=identity,desired=desired_name,state='pending',code=0}
            rawset(_G,key,request)
            local captured=request
            manager:ReqChangePlayerName(desired_name,function(code,_)
                local n=tonumber(code)
                if not n or n~=math.floor(n) or math.abs(n)>2147483647 then
                    captured.state='pending';captured.error='invalid rename callback code';return
                end
                captured.code=n
                captured.state=n==0 and 'sync' or 'rejected'
            end)
        end
    else
        assert(operation=='read','invalid operation')
    end
    if request and request.state=='sync' and name==request.desired then request.state='success' end
    return encode({name=name,identity=identity,desired=request and request.desired or '',
        state=request and request.state or 'idle',code=request and request.code or 0,
        error=request and request.error or ''})
end)
if ok then return result end
return encode({state='unavailable',error=tostring(result):sub(1,512)})
