"""Build deterministic flash assets and shared localization tables."""
import json,gzip
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
locales={p.stem:json.loads(p.read_text()) for p in sorted((ROOT/'web/locales').glob('*.json'))}
keys=sorted(set.union(*(set(d) for d in locales.values())))
for code,d in locales.items():
 if set(d)!=set(keys):raise ValueError('Missing locale keys: '+code)
q=lambda s:json.dumps(s,ensure_ascii=False)
# The firmware's table holds only the keys it can ask for: every key quoted in src/, plus the
# families it builds at run time ("theme.color%d", "led.%s", ... and pieces like "month.").
# The web page reads web/locales/*.json itself. Leaving the web-only text out saves about
# 150 KB of flash; a key that is somehow missing shows as the key itself, never a crash.
import re
source=''.join(p.read_text() for p in sorted((ROOT/'src').glob('*.h'))+sorted((ROOT/'src').glob('*.cpp'))
               if p.name not in ('i18n.h','web_assets.h','ui_fonts.h'))
prefixes=set(re.findall(r'"([a-z]+(?:\.[A-Za-z0-9_]+)*\.)[A-Za-z0-9_]*%',source))|set(re.findall(r'"([a-z]+(?:\.[A-Za-z0-9_]+)*\.)"',source))
deviceKeys=sorted(k for k in keys if '"'+k+'"' in source or any(k.startswith(p) for p in prefixes))
lines=['#pragma once','#include <cstring>','namespace i18n {','static const char* codes[] = {'+','.join(map(q,locales))+'};','static const char* names[] = {'+','.join(q(d['_name']) for d in locales.values())+'};','static const char* keys[] = {'+','.join(map(q,deviceKeys))+'};','static const char* values[][sizeof(keys)/sizeof(keys[0])] = {']
for code,d in locales.items():lines.append('{'+','.join(q(d[k]) for k in deviceKeys)+'},')
lines+=['};','inline int index(const char* code){for(unsigned i=0;i<sizeof(codes)/sizeof(codes[0]);i++)if(!strcmp(code,codes[i]))return i;return -1;}','inline const char* text(const char* code,const char* key){int locale=index(code);if(locale<0)locale=index("en");for(unsigned i=0;i<sizeof(keys)/sizeof(keys[0]);i++)if(!strcmp(key,keys[i]))return values[locale][i];return key;}','}']
(ROOT/'src/i18n.h').write_text('\n'.join(lines)+'\n')
# The ESP32 WebServer answers one connection at a time and only keeps a few waiting, so a
# page that asks for ~17 files at once (Chrome opens six connections in parallel) loses
# some of them while a TLS fetch holds the loop. The served page therefore inlines the
# stylesheet and sidebar icons and loads one script bundle; jsQR is fetched on demand.
import re,base64
web=ROOT/'web'
icons={p.stem:'data:image/svg+xml;base64,'+base64.b64encode(p.read_bytes()).decode() for p in sorted((web/'icons').glob('*.svg'))}
page=(web/'index.html').read_text()
page=page.replace('<link rel="stylesheet" href="/style.css">','<style>'+(web/'style.css').read_text().replace('</','<\\/')+'</style>')
bundled=['vendor/sjcl.js','screen-codec.js','app.js','mfa.js','alarm.js','calendar.js','air.js','radio.js','files.js']
for name in bundled+['vendor/jsQR.js']:
 tag='<script defer src="/%s"></script>'%name
 if tag not in page:raise ValueError('index.html lacks '+tag)
 page=page.replace(tag,'<script defer src="/bundle.js"></script>' if name==bundled[-1] else '')
page=re.sub(r'src="/icons/([a-z0-9-]+)\.svg"',lambda m:'src="%s"'%icons[m.group(1)],page)
bundle='const ICON_DATA='+json.dumps(icons)+';\n'+'\n;\n'.join((web/name).read_text() for name in bundled)
out=ROOT/'build/web';out.mkdir(parents=True,exist_ok=True)
(out/'index.html').write_text(page);(out/'bundle.js').write_text(bundle)
files={'index.html':out/'index.html','bundle.js':out/'bundle.js'}
assets=[('index_html','text/html; charset=utf-8','index.html'),('bundle_js','application/javascript; charset=utf-8','bundle.js')]
# Individual files stay available (older cached pages, tests, the lazy jsQR load).
assets+=[('style_css','text/css; charset=utf-8','style.css'),('app_js','application/javascript; charset=utf-8','app.js'),('zones_json','application/json; charset=utf-8','zones.json')]
assets += [(p.stem.replace('-','_')+'_js','application/javascript; charset=utf-8',str(p.relative_to(ROOT/'web'))) for p in sorted((ROOT/'web/vendor').glob('*.js'))]
assets += [('screen_codec_js','application/javascript; charset=utf-8','screen-codec.js')]
assets += [('mfa_js','application/javascript; charset=utf-8','mfa.js')]
assets += [('alarm_js','application/javascript; charset=utf-8','alarm.js')]
assets += [('calendar_js','application/javascript; charset=utf-8','calendar.js'),('air_js','application/javascript; charset=utf-8','air.js')]
assets += [('radio_js','application/javascript; charset=utf-8','radio.js')]  # files.js: only in bundle.js (new file, no older page loads it alone)
assets += [(code+'_json','application/json; charset=utf-8','locales/'+code+'.json') for code in locales]
assets += [(p.stem.replace('-','_')+'_svg','image/svg+xml','icons/'+p.name) for p in sorted((ROOT/'web/icons').glob('*.svg'))]
lines=['#pragma once','#include <Arduino.h>']
for name,mime,path in assets:
 data=gzip.compress((files.get(path) or ROOT/'web'/path).read_bytes(),mtime=0)
 lines.append('static const uint8_t asset_%s[] PROGMEM = {%s};'%(name,','.join('0x%02x'%b for b in data)))
lines+=['struct WebAsset {const char* path;const char* type;const uint8_t* data;size_t length;};','static const WebAsset webAssets[] = {']
for name,mime,path in assets:
 route='/' if path=='index.html' else '/'+path
 lines.append('{%s,%s,asset_%s,sizeof(asset_%s)},'%(q(route),q(mime),name,name))
lines+=['};']
(ROOT/'src/web_assets.h').write_text('\n'.join(lines)+'\n')
print(len(assets),'compressed web assets;',len(keys),'shared locale keys;',len(deviceKeys),'in the firmware')
