#if defined(ESP32)

#include "debug.hpp"
#include "../pmCommonLib.hpp"

// The page is drawn by the script from /api/debug/state. Everything that
// comes from the device is put in as text (textContent), never as HTML.
static const char DEBUG_PAGE[] PROGMEM = R"HTML(
<style>
.dbg h3{margin-top:28px}
.dbg table{width:100%;border-collapse:collapse;font-size:.9rem}
.dbg th{text-align:left;font-size:.75rem;text-transform:uppercase;letter-spacing:.04em;color:#555;padding:6px 10px 6px 0;border-bottom:2px solid #ddd}
.dbg td{padding:6px 10px 6px 0;border-bottom:1px solid #eee;vertical-align:top}
.dbg .mono{font-family:ui-monospace,Consolas,monospace}
.dbg .tag{display:inline-block;padding:1px 8px;border-radius:10px;font-size:.78rem;font-weight:600;background:#e8eaee;color:#444;margin:0 4px 2px 0}
.dbg .tag.found{background:#e3f4ea;color:#1b5e3a}
.dbg .tag.missing,.dbg .tag.noanswer{background:#fdeaea;color:#8a1f1f}
.dbg .tag.unknown{background:#fff3d6;color:#7a5a00}
.dbg .tag.warn{background:#fff3d6;color:#7a5a00}
.dbg .bits{display:inline-grid;grid-auto-flow:column;grid-template-rows:auto auto auto;gap:2px 2px}
.dbg .bits span{min-width:34px;text-align:center;padding:2px 4px;font-size:.78rem}
.dbg .bits .n{color:#777}
.dbg .bits .b{font-family:ui-monospace,Consolas,monospace;font-weight:700;border-radius:3px;background:#eef0f3}
.dbg .bits .b.on{background:#034078;color:#fff}
.dbg .bits .b.set{cursor:pointer;outline:1px dashed #1282A2}
.dbg .bits .l{color:#034078;font-size:.72rem;white-space:nowrap;padding:2px 6px}
.dbg .chg{box-shadow:0 0 0 3px #f5a623}
.dbg .lvl{display:inline-block;min-width:22px;text-align:center;border-radius:3px;font-weight:700;background:#eef0f3}
.dbg .lvl.on{background:#034078;color:#fff}
.dbg .kv{display:grid;grid-template-columns:auto auto;gap:2px 14px;justify-content:start}
.dbg .kv .k{color:#555}
.dbg .bar{display:flex;flex-wrap:wrap;align-items:center;gap:12px;margin-bottom:8px}
.dbg button{padding:6px 14px;font-size:.85rem}
.dbg select,.dbg input[type=number]{width:auto;padding:4px 8px;font-size:.85rem}
.dbg .outs{display:grid;grid-template-columns:auto minmax(140px,260px) auto auto;gap:6px 12px;align-items:center;justify-content:start;margin-top:8px}
.dbg .outs button{padding:3px 8px;margin:0 4px 0 0}.dbg .outs>span{white-space:nowrap}
.dbg .outs input[type=range]{width:100%;padding:0}
.dbg .muted{color:#777;font-size:.85rem}
.dbg .scroll{overflow-x:auto}
#dbgError{display:none}
</style>
<div class="dbg">
<div id="dbgError" class="notice error"></div>
<div id="dbgRoot"><p class="muted">Loading ...</p></div>
</div>
<script>
(function(){
var root=document.getElementById('dbgRoot'),errorBox=document.getElementById('dbgError');
var previous={},current={},allowWrite=false,restarting=false,timer=null,lastState=null,pollFailed=false,dragging=false;

function isOutput(outputs,index){return index<32?((outputs.mask>>>index)&1)===1:outputs.mask===4294967295;}

function el(tag,cls,text){var e=document.createElement(tag);if(cls)e.className=cls;if(text!==undefined&&text!==null)e.textContent=text;return e;}
function hex(n){return '0x'+(n<16?'0':'')+n.toString(16).toUpperCase();}
function showError(text){errorBox.textContent=text||'';errorBox.style.display=text?'block':'none';}

// Marks an element when its value differs from the last poll
function track(key,value,element){
  current[key]=value;
  if(previous.hasOwnProperty(key)&&previous[key]!==value)element.classList.add('chg');
  return element;
}

function send(params){
  var body=Object.keys(params).map(function(k){return encodeURIComponent(k)+'='+encodeURIComponent(params[k]);}).join('&');
  return fetch('/api/debug/cmd',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:body})
    .then(function(r){return r.text().then(function(t){if(!r.ok)throw new Error(t||('HTTP '+r.status));showError('');});})
    .catch(function(e){showError(e.message);});
}

function button(text,onclick,cls){var b=el('button',cls,text);b.type='button';b.onclick=onclick;return b;}

// One row per output that takes a number: slider, number, start/middle/end
function renderOutputs(outputs,device,busIndex){
  var box=el('div','outs');
  for(var i=0;i<outputs.count;i++)if(isOutput(outputs,i))(function(i){
    var now=outputs.values&&outputs.values[i]!==undefined?outputs.values[i]:0,sent=0,label=(device.labels&&device.labels[i])||('Output '+i);
    var slider=el('input'),number=el('input');
    slider.type='range';number.type='number';
    [slider,number].forEach(function(e){e.min=0;e.max=outputs.max;e.value=now;e.setAttribute('aria-label',label);});
    function set(value){
      value=Math.max(0,Math.min(outputs.max,Math.round(Number(value)||0)));
      slider.value=number.value=value;sent=Date.now();
      return send({a:'out',bus:busIndex,addr:device.address,output:i,value:value});
    }
    function done(value){dragging=false;slider.blur();number.blur();set(value).then(poll);}
    slider.oninput=function(){dragging=true;number.value=slider.value;if(Date.now()-sent>200)set(slider.value);};
    slider.onchange=function(){done(slider.value);};
    number.onchange=function(){done(number.value);};
    box.appendChild(el('span',null,label));box.appendChild(slider);box.appendChild(number);
    var quick=el('span');
    [['0',0],['1/2',Math.round(outputs.max/2)],['Max',outputs.max]].forEach(function(q){quick.appendChild(button(q[0],function(){done(q[1]);}));});
    box.appendChild(quick);
  })(i);
  return box;
}

function renderReading(reading,device,key,outputs,busIndex){
  var box=el('div');
  if(!reading.ok){box.appendChild(el('span','tag noanswer','no answer'));return box;}

  if(reading.bitCount){
    var grid=el('div','bits');
    var any=false;
    for(var bit=reading.bitCount-1;bit>=0;bit--){
      (function(bit){
        // An output shows what was set here: a lit LED can pull its pin down to 0
        var level=(reading.bits>>>bit)&1,written=outputs&&outputs.set!==undefined&&isOutput(outputs,bit),on=written?(outputs.set>>>bit)&1:level;
        var canSet=allowWrite&&outputs&&busIndex!==null&&isOutput(outputs,bit);
        if(canSet)any=true;
        grid.appendChild(el('span','n','P'+bit));
        var cell=track(key+'/b'+bit,on,el('span','b'+(on?' on':'')+(canSet?' set':''),String(on)));
        if(canSet){cell.title='Click to set this pin to '+(on?0:1)+(written&&on!==level?' (set to '+on+', the pin reads '+level+')':'');cell.onclick=function(){send({a:'out',bus:busIndex,addr:device.address,output:bit,value:on?0:1}).then(poll);};}
        grid.appendChild(cell);
        var label=(device.labels&&device.labels[bit])||'';
        var l=el('span','l',label);l.title=label;grid.appendChild(l);
      })(bit);
    }
    box.appendChild(grid);
    if(any)box.appendChild(el('div','muted','Outlined pins are outputs: click to switch.'));
    return box;
  }

  var kv=el('div','kv');
  (reading.values||[]).forEach(function(value,index){
    var name=outputs&&outputs.values&&device.labels&&device.labels[index];
    kv.appendChild(el('span','k',value.l+(name?' ('+name+')':'')));
    var v=track(key+'/v'+index,value.v,el('span','mono',value.v+(value.u?' '+value.u:'')));
    kv.appendChild(v);
  });
  box.appendChild(kv);

  if(allowWrite&&outputs&&busIndex!==null)box.appendChild(renderOutputs(outputs,device,busIndex));
  return box;
}

function renderBus(bus,debug){
  var box=el('div');
  box.appendChild(el('h3',null,'I2C: '+(bus.name||('Bus '+bus.index))));
  var bar=el('div','bar');
  bar.appendChild(el('span','muted','SDA '+bus.sda+', SCL '+bus.scl+', '+(bus.frequency/1000)+' kHz'));
  bar.appendChild(button(bus.scanning?'Scanning ...':'Scan again',function(){send({a:'scan',bus:bus.index}).then(poll);}));
  if(bus.failed)bar.appendChild(el('span','tag missing','the bus does not respond'));
  box.appendChild(bar);

  if(!bus.devices.length){box.appendChild(el('p','muted',bus.scanned?'Nothing answers on this bus.':'Not scanned yet.'));return box;}

  var wrap=el('div','scroll'),table=el('table'),head=el('tr');
  ['Address','Name','Type','State','Data'].forEach(function(t){head.appendChild(el('th',null,t));});
  table.appendChild(head);

  bus.devices.forEach(function(device){
    var key='i2c/'+bus.index+'/'+device.address,row=el('tr');
    row.appendChild(el('td','mono',hex(device.address)));
    row.appendChild(el('td',null,device.name||''));

    var typeCell=el('td');
    if(device.candidates&&device.candidates.length){
      var select=el('select');
      var none=el('option',null,'choose ...');none.value='';select.appendChild(none);
      var safe={};
      device.candidates.forEach(function(c){safe[c.name]=c.safe;var o=el('option',null,c.name);o.value=c.name;if(device.known&&c.name===device.type)o.selected=true;select.appendChild(o);});
      select.onchange=function(){
        select.blur();
        var pick=select.value;
        // Reading most types starts with sending a register number. To a device of another kind that is a command.
        if(pick&&!safe[pick]&&!confirm('Reading a '+pick+' sends data to the device. If it is something else, that can change its state (switch its outputs, for example). It is read in debug mode only. Choose '+pick+'?')){
          select.value=device.known?device.type:'';return;
        }
        send({a:'type',bus:bus.index,addr:device.address,type:pick}).then(poll);
      };
      typeCell.appendChild(select);
      if(!device.known&&device.type)typeCell.appendChild(el('div','muted',device.type+' (not in the catalogue)'));
    }else{
      typeCell.appendChild(el('span',null,device.type||'?'));
      if(!device.known&&device.type)typeCell.appendChild(el('div','muted','not in the catalogue'));
    }
    if(device.hints&&device.hints.length)typeCell.appendChild(el('div','muted','could also be: '+device.hints.join(', ')));
    row.appendChild(typeCell);

    var stateCell=el('td');
    var names={found:'found',missing:'missing',unknown:'not registered',noanswer:'no answer',pending:'...'};
    stateCell.appendChild(track(key+'/state',device.state,el('span','tag '+device.state,names[device.state]||device.state)));
    row.appendChild(stateCell);

    var data=el('td');
    if(device.state==='missing'||device.state==='pending'){}
    else if(!device.known)data.appendChild(el('span','muted',device.candidates&&device.candidates.length?'Choose a type to see its data.':(device.type?'Known by name only, the library cannot read it.':'Something answers here, the library does not know what.')));
    else if(!device.readable)data.appendChild(el('span','tag warn','debug mode only'));
    else if(device.reading)data.appendChild(renderReading(device.reading,device,key,debug?device.outputs:null,bus.index));
    else data.appendChild(el('span','muted','reading ...'));
    row.appendChild(data);

    table.appendChild(row);
  });

  wrap.appendChild(table);box.appendChild(wrap);
  return box;
}

function renderSpi(list){
  var box=el('div');
  box.appendChild(el('h3',null,'SPI'));
  if(!list.length){box.appendChild(el('p','muted','No SPI devices registered. SPI has no addresses, so devices cannot be found; the application has to register them.'));return box;}

  var wrap=el('div','scroll'),table=el('table'),head=el('tr');
  ['Name','Pins','Data'].forEach(function(t){head.appendChild(el('th',null,t));});
  table.appendChild(head);

  list.forEach(function(device,index){
    var row=el('tr');
    var name=el('td',null,device.name);
    if(device.software)name.appendChild(el('div','muted','software SPI'));
    row.appendChild(name);

    var pins=el('td');
    device.pins.forEach(function(p){pins.appendChild(el('span','tag',p.name+' '+p.pin));});
    row.appendChild(pins);

    var data=el('td');
    if(!device.hasRead)data.appendChild(el('span','muted','This device cannot be read.'));
    else if(!device.readable)data.appendChild(el('span','tag warn','debug mode only'));
    else if(device.reading)data.appendChild(renderReading(device.reading,device,'spi/'+index,null,null));
    else data.appendChild(el('span','muted','reading ...'));
    row.appendChild(data);
    table.appendChild(row);
  });

  wrap.appendChild(table);box.appendChild(wrap);
  return box;
}

function renderPins(pins){
  var box=el('div');
  box.appendChild(el('h3',null,'GPIO'));
  var wrap=el('div','scroll'),table=el('table'),head=el('tr');
  var columns=['Pin','Name','Used by','Direction','Level','Notes'];
  if(allowWrite)columns.push('Set');
  columns.forEach(function(t){head.appendChild(el('th',null,t));});
  table.appendChild(head);

  pins.forEach(function(pin){
    var key='pin/'+pin.pin,row=el('tr');
    row.appendChild(el('td','mono',String(pin.pin)));
    row.appendChild(el('td',null,pin.name||''));
    row.appendChild(el('td',null,pin.use||''));
    row.appendChild(el('td',null,{out:'output','in':'input',off:'off'}[pin.dir]||pin.dir));

    var level=el('td');
    if(pin.level===undefined)level.appendChild(el('span','muted','-'));
    else level.appendChild(track(key+'/level',pin.level,el('span','lvl'+(pin.level?' on':''),String(pin.level))));
    row.appendChild(level);

    var notes=el('td');
    if(pin.reserved)notes.appendChild(el('span','tag missing','flash / reserved'));
    if(pin.usb)notes.appendChild(el('span','tag missing','USB'));
    if(pin.strapping)notes.appendChild(el('span','tag warn','boot pin'));
    if(pin.locked)notes.appendChild(el('span','tag missing','locked'));
    if(pin.device)notes.appendChild(el('span','tag','belongs to a device'));
    if(pin.set)notes.appendChild(el('span','tag found','set here: '+pin.set));
    row.appendChild(notes);

    if(allowWrite){
      var set=el('td');
      if(pin.switchable){
        var select=el('select');
        [['','set ...'],['in','input'],['pullup','input, pull-up'],['pulldown','input, pull-down'],['low','output low'],['high','output high'],['blink','blink']].forEach(function(o){
          var option=el('option',null,o[1]);option.value=o[0];select.appendChild(option);});
        select.onchange=function(){select.blur();if(select.value)send({a:'pin',pin:pin.pin,v:select.value}).then(poll);};
        set.appendChild(select);
      }
      row.appendChild(set);
    }
    table.appendChild(row);
  });

  wrap.appendChild(table);box.appendChild(wrap);
  return box;
}

function renderMode(state){
  var debug=state.mode==='debug',box=el('div');
  box.appendChild(el('h3',null,'Mode'));
  box.appendChild(el('p',null,debug
    ?'Debug mode: the application is switched off. All devices can be read; outputs and free pins can be set. The next restart returns to normal operation.'
    :'Normal operation: the application is running. This page only looks: pin levels and the devices that are safe to read next to it.'));

  if(state.loopGapMs)box.appendChild(el('p','muted','Main loop: longest round '+state.loopGapMs+' ms, of which this page '+state.loopWorkMs+' ms (last 10 s).'));
  if(!state.loopRunning)box.appendChild(el('p','notice error','The application does not call pmCommonLib.Debug.Loop() at the moment: devices are not scanned or read.'));

  var bar=el('div','bar');
  if(!debug&&!state.modeSupported){
    box.appendChild(el('p','muted','This application does not support debug mode.'));
    return box;
  }
  if(debug&&state.modeHeldBy){
    box.appendChild(el('p','muted','Debug mode is held by: '+state.modeHeldBy+'. It ends when that is released.'));
  }else bar.appendChild(button(debug?'Back to normal operation':'Restart in debug mode',function(){
    var question=debug?'Restart the device in normal operation?':'Restart the device in debug mode? The application stays switched off until the next restart.';
    if(!confirm(question))return;
    send({a:'mode',v:debug?'normal':'debug'}).then(function(){
      if(errorBox.style.display==='block')return;
      restarting=true;root.textContent='';root.appendChild(el('p','notice','Restarting ... this page reloads in a few seconds.'));
      setTimeout(function(){location.reload();},12000);
    });
  },debug?'':'btn-danger'));

  if(debug){
    var label=el('label'),box2=el('input');box2.type='checkbox';box2.checked=allowWrite;
    box2.onchange=function(){allowWrite=box2.checked;if(lastState)render(lastState);};
    label.appendChild(box2);label.appendChild(document.createTextNode(' Allow writing (set pins and outputs)'));
    bar.appendChild(label);
  }
  box.appendChild(bar);
  return box;
}

function render(state){
  var debug=state.mode==='debug';
  if(!debug)allowWrite=false;
  lastState=state;
  current={};
  var fragment=document.createDocumentFragment();
  fragment.appendChild(renderMode(state));
  if(!state.buses.length)fragment.appendChild(el('p','muted','No I2C buses registered by the application.'));
  state.buses.forEach(function(bus){fragment.appendChild(renderBus(bus,debug));});
  fragment.appendChild(renderSpi(state.spi));
  fragment.appendChild(renderPins(state.pins));
  root.textContent='';root.appendChild(fragment);
  previous=current;
}

// Do not redraw under the user's hands
function busy(){if(dragging)return true;var a=document.activeElement;return a&&root.contains(a)&&(a.tagName==='SELECT'||(a.tagName==='INPUT'&&a.type==='number'));}

function poll(){
  if(restarting)return;
  clearTimeout(timer);
  fetch('/api/debug/state').then(function(r){if(!r.ok)throw new Error('HTTP '+r.status);return r.json();})
    .then(function(state){if(pollFailed){pollFailed=false;showError('');}if(!busy()&&!restarting)render(state);})
    .catch(function(){pollFailed=true;showError('No answer from the device. The values below are old.');})
    .then(function(){timer=setTimeout(poll,1000);});
}

if(window.PM_DEBUG_DEMO)render(window.PM_DEBUG_DEMO);else poll();
})();
</script>
)HTML";

static String debugPage(AsyncWebServerRequest *request)
{
    return FPSTR(DEBUG_PAGE);
}

static void handleDebugState(AsyncWebServerRequest *request)
{
    static uint32_t lastSendMs = 0;
    uint32_t started = millis();

    JsonDocument doc;
    pmCommonLib.Debug.FillState(doc);
    doc["lastHandlerMs"] = lastSendMs;

    // Into a string of the right size, not into an AsyncResponseStream: that
    // one takes the text byte by byte, which made one answer last seconds
    // (growing buffer) or a third of a second (buffer of the right size).
    String body;
    body.reserve(measureJson(doc) + 1);
    serializeJson(doc, body);

    AsyncWebServerResponse *response = request->beginResponse(200, "application/json", body);
    response->addHeader("Cache-Control", "no-store");
    lastSendMs = millis() - started;
    request->send(response);
}

static void handleDebugCommand(AsyncWebServerRequest *request)
{
    // Only the device's own page may send commands
    if(!pmConfigHandler::SameOrigin(request))
    {
        request->send(403, "text/plain", "Forbidden");
        return;
    }

    auto param = [request](const char *name) -> String
    {
        return request->hasParam(name, true) ? request->getParam(name, true)->value() : String("");
    };

    String action = param("a");

    if(action == "mode")
    {
        String wanted = param("v");
        if(wanted != "debug" && wanted != "normal")
        {
            request->send(400, "text/plain", "unknown mode");
            return;
        }

        if(!pmCommonLib.Debug.RequestMode(wanted == "debug"))
        {
            request->send(500, "text/plain", "debug mode is not available");
            return;
        }

        pmLogging.LogLn("Debug: restarting in " + wanted + " mode on user request");
        pmCommonLib.ConfigHandler.RequestReboot();
        request->send(200, "text/plain", "ok");
        return;
    }

    String error = pmCommonLib.Debug.Command(action, param);
    if(error.length() > 0)
        request->send(400, "text/plain", error);
    else
        request->send(200, "text/plain", "ok");
}

void pmDebugClass::Begin()
{
    ConfigHTTPRegisterFunction page = debugPage;
    pmCommonLib.ConfigHandler.RegisterConfigPage("debug", page, page, "Debug", true);

    pmCommonLib.WebServer.RegisterOn("/api/debug/state", handleDebugState);
    pmCommonLib.WebServer.RegisterOn("/api/debug/cmd", handleDebugCommand, HTTP_POST);
}

#endif
