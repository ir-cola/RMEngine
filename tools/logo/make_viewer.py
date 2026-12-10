# bike3d.html を、three.js を中に入れた 1 つの HTML (回して見る表示) にまとめる。
#   python3 make_viewer.py three.js のフォルダ(node_modules/three) 出力.html
import re, sys, pathlib
here = pathlib.Path(__file__).parent
three = pathlib.Path(sys.argv[1])
esc = lambda t: t.replace('</script', '<\\/script')
src = (here / 'bike3d.html').read_text(encoding='utf-8')
body = src[src.index('<script type="module">') + len('<script type="module">'):src.rindex('</script>')]
body = body.replace("import * as THREE from 'three';",
    "const blob=id=>URL.createObjectURL(new Blob([document.getElementById(id).textContent],{type:'text/javascript'}));\n"
    "const tu=blob('three-src');const THREE=await import(tu);")
body = body.replace("await import('three/addons/controls/OrbitControls.js')",
    "await import(URL.createObjectURL(new Blob([document.getElementById('orbit-src').textContent.replace(/from 'three'/,\"from '\"+tu+\"'\")],{type:'text/javascript'})))")
body = body.replace("q.get('pass')||'normal'", "q.get('pass')||'view'")
out = ('<!doctype html><html><head><meta charset="utf-8"><title>STELLA PORTO bike</title></head><body style="margin:0">\n'
       '<script type="text/plain" id="three-src">' + esc((three / 'build/three.module.min.js').read_text(encoding='utf-8')) + '</script>\n'
       '<script type="text/plain" id="orbit-src">' + esc((three / 'examples/jsm/controls/OrbitControls.js').read_text(encoding='utf-8')) + '</script>\n'
       '<script type="module">' + body + '</script></body></html>\n')
pathlib.Path(sys.argv[2]).write_text(out, encoding='utf-8')
print(len(out) // 1024, 'KB')
