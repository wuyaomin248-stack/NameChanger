"""Run production Lua against the observed metadata/request boundary."""
from pathlib import Path
import json
from lupa import LuaRuntime

ROOT = Path(__file__).resolve().parent.parent
SCRIPT = (ROOT / 'rename.lua').read_text(encoding='utf-8')
FIXTURE = r'''
local function arr(items)
 local a={Length=#items};for i,v in ipairs(items)do a[i-1]=v end;return a
end
local function typed(o,name,fields,props)
 function o:GetType()
  return {FullName=name,GetField=function(_,key)
   local t=fields and fields[key];if not t then return nil end
   return {FieldType={FullName=t},GetValue=function()return o[key]end}
  end,GetProperty=function(_,key)
   local t=props and props[key];if not t then return nil end
   return {PropertyType={FullName=t},GetValue=function()return o[key]end}
  end,GetMethods=function()return methods end}
 end;return o
end
methods=arr({{Name='ReqChangePlayerName',IsStatic=false,ReturnType={FullName='System.Void'},
 GetParameters=function()return arr({{ParameterType={FullName='System.String'}},
 {ParameterType={FullName='Azur.Gameplay.Core.Net.OnNetMsgCallback'}}})end}})
info=typed({playerName='Old',id=42,zoneId=7},'Azur.Gameplay.PlayerModule.PlayerInfoData',
 {playerName='System.String',id='System.UInt32',zoneId='System.Int32'})
data=typed({baseInfoData=info},'Azur.Gameplay.PlayerModule.MyPlayerData',
 {baseInfoData='Azur.Gameplay.PlayerModule.PlayerInfoData'})
manager=typed({myPlayerData=data},'Azur.Gameplay.PlayerModule.PlayerManager',{},
 {myPlayerData='Azur.Gameplay.PlayerModule.MyPlayerData'})
sent=0
function manager:ReqChangePlayerName(name,cb)
 sent=sent+1;sent_name=name;callback=cb
end
world={playerMgr=manager}
CS={Lens={Gameplay={Modules={Azur={AzurWorld=world}}}},
 System={Enum={Parse=function()return 52 end},Reflection={BindingFlags={}}}}
typeof=function(v)return v end
'''


def fixture():
    lua = LuaRuntime(unpack_returned_tuples=True)
    lua.execute(FIXTURE)
    return lua


def run(lua, operation='read', desired='New', identity='7:42'):
    lua.globals().test_name = desired
    lua.globals().test_identity = identity
    return json.loads(lua.execute('local operation=' + json.dumps(operation) +
        '\nlocal desired_name=test_name\nlocal expected_identity=test_identity\n' + SCRIPT))


checks = 0

def check(value):
    global checks
    assert value
    checks += 1


lua = fixture()
r = run(lua)
check(r['state'] == 'idle' and r['name'] == 'Old' and r['identity'] == '7:42')
check(lua.globals().sent == 0)
r = run(lua, 'submit', '星原旅行者')
check(r['state'] == 'pending' and r['name'] == 'Old')
check(lua.globals().sent == 1 and lua.globals().sent_name == '星原旅行者')
check(run(lua, 'submit', 'Second')['desired'] == '星原旅行者' and lua.globals().sent == 1)
lua.execute('callback(0,{})')
check(run(lua)['state'] == 'sync')  # callback alone cannot claim success
lua.execute('info.playerName=sent_name')
r = run(lua)
check(r['state'] == 'success' and r['name'] == '星原旅行者')
check(run(lua)['state'] == 'success' and lua.globals().sent == 1)
print('PASS request flow: read-only refresh, exact UTF-8, duplicate suppression, callback plus readback')

lua = fixture()
run(lua, 'submit')
lua.execute('callback(17031,{})')
r = run(lua)
check(r['state'] == 'rejected' and r['code'] == 17031 and r['name'] == 'Old')
check(run(lua, 'submit', 'Retry')['state'] == 'pending' and lua.globals().sent == 2)
for bad in ('', '   ', 'x\ny', '<b>name</b>', 'x\x00y', 'x' * 257):
    other = fixture()
    check(run(other, 'submit', bad)['state'] == 'unavailable' and other.globals().sent == 0)
other = fixture()
check(run(other, 'submit', 'Old')['state'] == 'unavailable' and other.globals().sent == 0)
print('PASS rejection and invalid inputs: server code retained, no player-data write, no invalid request')

lua = fixture()
check(run(lua, 'submit', identity='7:99')['state'] == 'changed' and lua.globals().sent == 0)
run(lua, 'submit')
lua.execute('old_callback=callback;info.id=43;info.playerName="Other"')
check(run(lua)['state'] == 'changed')
lua.execute('old_callback(0,{})')
check(run(lua)['state'] == 'idle' and run(lua)['name'] == 'Other')
check(run(lua, 'submit', 'Next', '7:43')['state'] == 'pending' and lua.globals().sent == 2)
print('PASS account changes: stale queued intent and late callback cannot affect the new account')

for mutate in (
    'manager.myPlayerData=nil', 'world.playerMgr=nil', 'info.id=0',
    'methods[0].IsStatic=true', 'methods[0].ReturnType.FullName="System.Boolean"',
    'methods[0].GetParameters=function()return{Length=1}end',
    'local m=methods[0];methods[1]=m;methods.Length=2',
    'data.GetType=function()return{GetField=function()return{FieldType={FullName="System.Int32"}}end}end'
):
    other = fixture()
    other.execute(mutate)
    r = run(other, 'submit')
    check(r['state'] == 'unavailable' and r['error'] and other.globals().sent == 0)
for value in ('quote" slash\\', "'; injected=true; --", '星原🍀'):
    other = fixture()
    check(run(other, 'submit', value)['desired'] == value)
    check(other.globals().injected is None)
print('PASS metadata mismatch and text escaping: fail before request, preserve literal input')

lua = fixture()
lua.execute('manager.ReqChangePlayerName=function(self,name,cb)sent=sent+1;error("transport outcome unknown")end')
check(run(lua, 'submit')['state'] == 'unavailable')
check(run(lua)['state'] == 'pending')
check(run(lua, 'submit', 'Again')['state'] == 'pending' and lua.globals().sent == 1)
lua = fixture()
run(lua, 'submit')
lua.execute('callback("bad",{})')
check(run(lua)['state'] == 'pending')
check(run(lua, 'submit', 'Another')['state'] == 'pending' and lua.globals().sent == 1)
print(f'PASS uncertain transport and malformed callback: no automatic resend; {checks} assertions total')
