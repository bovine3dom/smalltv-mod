"""Exercise the Remote PNG form in headless Chromium with a mock settings API."""
from pathlib import Path
import subprocess
import tempfile

html = Path('src/webui.html').read_text()
mock = r'''
var saved = null;
j = function(url, options) {
  if (options) {saved = JSON.parse(options.body); return Promise.resolve({ok:true});}
  return Promise.resolve({mode:'remote',remote:{url:'https://test/smalltv/?key=bins',pollSec:37},features:{managed:true}});
};
loadStatus = function() {};
function check(test, why) { if (!test) throw new Error(why); }
loadConfig().then(function() {
  check($('authCard').hidden && !$('fleetCard').hidden && !collect().auth, 'managed settings');
  check(!$('remoteRow').hidden && gv('remotePoll')==='37', 'load');
  check($('remoteUrl').type==='url' && gv('remoteUrl')==='https://test/smalltv/?key=bins', 'show saved URL');
  sv('mode','stocks'); modeChanged();
  check($('remoteRow').hidden && !collect().remote, 'hidden mode');
  sv('mode','remote'); modeChanged();
  sv('remoteUrl','https:///missing-host'); saveAll();
  check(!saved, 'reject empty host');
  sv('remoteUrl','https://test/smalltv/?key=example'); saveAll();
  check(saved.mode==='remote' && saved.remote.url===gv('remoteUrl') && saved.remote.pollSec===37,'save');
}).then(function(){
  check(gv('remoteUrl')==='https://test/smalltv/?key=example', 'show edited URL');
  sv('remoteUrl','');
  check(collect().remote.url==='', 'clear');
  document.body.textContent='PASS';
}).catch(function(e){document.body.textContent='FAIL: '+e.stack;});
'''
html = html.replace('loadConfig().then(loadStatus,loadStatus);', mock)
with tempfile.TemporaryDirectory() as tmp:
    page = Path(tmp, 'form.html')
    page.write_text(html)
    result = subprocess.run(['chromium', '--headless', '--disable-gpu', '--disable-background-networking',
                             '--user-data-dir=' + tmp + '/profile', '--dump-dom', page.as_uri()],
                            capture_output=True, text=True, timeout=30, check=True)
    assert result.stdout.partition('<body>')[2].partition('</body>')[0].strip() == 'PASS', result.stdout[-450:]
    print('Remote PNG settings form passed')
