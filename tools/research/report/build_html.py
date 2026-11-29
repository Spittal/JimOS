"""Convert the report markdown into a self-contained HTML site. Usage: python3 -I build_html.py IN.md OUT.html"""
import html
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import diagrams  # noqa: E402

C_KEYWORDS = {"static", "int", "void", "const", "struct", "unsigned", "return", "if", "else", "short", "char",
              "volatile", "for", "while", "sizeof", "enum", "signed", "long"}


def slug(s, used):
    base = re.sub(r"[^a-z0-9]+", "-", re.sub(r"<[^>]+>", "", s).lower()).strip("-")[:60] or "s"
    out, i = base, 2
    while out in used:
        out, i = f"{base}-{i}", i + 1
    used.add(out)
    return out


def inline(text):
    codes = []

    def keep_code(m):
        codes.append(m.group(1))
        return f"\x00{len(codes) - 1}\x00"

    text = re.sub(r"`([^`]+)`", keep_code, text)
    links = []

    def keep_link(m):
        links.append((m.group(1), m.group(2)))
        return f"\x01{len(links) - 1}\x01"

    text = re.sub(r"\[([^\]]+)\]\(([^)\s]+)\)", keep_link, text)
    text = html.escape(text, quote=False)
    text = re.sub(r"\*\*(.+?)\*\*", r"<strong>\1</strong>", text)

    def put_link(m):
        label, url = links[int(m.group(1))]
        lab = inline(label)
        ext = ' target="_blank" rel="noopener"' if url.startswith("http") else ""
        return f'<a href="{html.escape(url)}"{ext}>{lab}</a>'

    text = re.sub(r"\x01(\d+)\x01", put_link, text)
    text = re.sub(r"\x00(\d+)\x00", lambda m: f"<code>{html.escape(codes[int(m.group(1))])}</code>", text)
    return text


def highlight(code):
    tok = re.compile(r"(/\*.*?\*/|//[^\n]*)|(\"(?:\\.|[^\"\\])*\")|(#\s*\w+)|\b(0x[0-9A-Fa-f]+|\d+)\b|\b([A-Za-z_]\w*)\b",
                     re.S)
    out, pos = [], 0
    for m in tok.finditer(code):
        out.append(html.escape(code[pos:m.start()]))
        s = html.escape(m.group(0))
        if m.group(1):
            out.append(f'<span class="tk-c">{s}</span>')
        elif m.group(2):
            out.append(f'<span class="tk-s">{s}</span>')
        elif m.group(3):
            out.append(f'<span class="tk-p">{s}</span>')
        elif m.group(4):
            out.append(f'<span class="tk-n">{s}</span>')
        else:
            w = m.group(5)
            if w in C_KEYWORDS:
                out.append(f'<span class="tk-k">{s}</span>')
            elif w.startswith(("opus_", "fw_", "OPUS_", "opl_")):
                out.append(f'<span class="tk-f">{s}</span>')
            elif w in {"SECTIONS", "NOLOAD", "DISCARD"}:
                out.append(f'<span class="tk-k">{s}</span>')
            else:
                out.append(s)
        pos = m.end()
    out.append(html.escape(code[pos:]))
    return "".join(out)


def table(lines):
    rows = [[c.strip() for c in ln.strip().strip("|").split("|")] for ln in lines]
    head, body = rows[0], rows[2:]
    cls = ' class="compare"' if head and head[0] == "Dimension" else ""
    h = "".join(f"<th>{inline(c)}</th>" for c in head)
    b = "".join("<tr>" + "".join(f"<td>{inline(c)}</td>" for c in r) + "</tr>" for r in body)
    return f'<div class="table-wrap"><table{cls}><thead><tr>{h}</tr></thead><tbody>{b}</tbody></table></div>'


def convert(md):
    lines = md.split("\n")
    out, toc, used = [], [], set()
    title, i, para = "", 0, []
    first_para_done = False

    def flush():
        nonlocal para, first_para_done
        if para:
            txt = " ".join(para)
            cls = ""
            if not first_para_done and title:
                cls = ' class="bluf"'
                first_para_done = True
            out.append(f"<p{cls}>{inline(txt)}</p>")
            para = []

    while i < len(lines):
        ln = lines[i]
        if ln.startswith("```"):
            flush()
            j = i + 1
            buf = []
            while not lines[j].startswith("```"):
                buf.append(lines[j])
                j += 1
            out.append(f'<pre class="code"><code>{highlight(chr(10).join(buf))}</code></pre>')
            i = j + 1
            continue
        m = re.match(r"<!-- DIAGRAM:(\w+) -->", ln.strip())
        if m:
            flush()
            out.append(diagrams.ALL[m.group(1)]())
            i += 1
            continue
        if ln.startswith("# "):
            flush()
            title = ln[2:].strip()
            out.append(f'<h1 id="top">{inline(title)}</h1>')
            i += 1
            continue
        if ln.startswith("## ") or ln.startswith("### "):
            flush()
            lvl = 2 if ln.startswith("## ") else 3
            txt = ln[lvl + 1:].strip()
            sid = slug(txt, used)
            toc.append((lvl, sid, txt))
            out.append(f'<h{lvl} id="{sid}">{inline(txt)}</h{lvl}>')
            i += 1
            continue
        if ln.startswith("|"):
            flush()
            tl = []
            while i < len(lines) and lines[i].startswith("|"):
                tl.append(lines[i])
                i += 1
            out.append(table(tl))
            continue
        if ln.startswith(">"):
            flush()
            bl = []
            while i < len(lines) and lines[i].startswith(">"):
                bl.append(lines[i][1:].strip())
                i += 1
            txt = " ".join(bl)
            if txt.startswith("**Verified vs inferred"):
                kind, label = "verified", "Verified vs inferred"
            elif txt.startswith("**Gotcha"):
                kind, label = "gotcha", "Gotcha"
            else:
                kind, label = "note", "Note"
            body = re.sub(r"^\*\*[^*]+\*\*\s*", "", txt)
            m2 = re.match(r"^\*\*([^*]+)\*\*", txt)
            if m2:
                label = m2.group(1).rstrip(".")
            out.append(f'<aside class="callout {kind}"><div class="callout-label">{html.escape(label)}</div>'
                       f'<p>{inline(body)}</p></aside>')
            continue
        if not ln.strip():
            flush()
            i += 1
            continue
        para.append(ln.strip())
        i += 1
    flush()
    return title, toc, "\n".join(out)


CSS = r"""
:root{--bg:#0a0a0d;--panel:#121218;--panel2:#181820;--line:#262632;--txt:#e6e4ee;--dim:#9a97ad;
--blue:#698EFF;--green:#00ED95;--white:#FFFFFF;--orange:#FF423F;--mono:ui-monospace,SFMono-Regular,Menlo,Consolas,"Liberation Mono",monospace;
--sans:-apple-system,BlinkMacSystemFont,"Segoe UI",Inter,Roboto,Helvetica,Arial,sans-serif}
*{box-sizing:border-box}
html{scroll-behavior:smooth;scroll-padding-top:20px}
body{margin:0;background:var(--bg);color:var(--txt);font-family:var(--sans);font-size:16.5px;line-height:1.68;
-webkit-font-smoothing:antialiased}
a{color:var(--blue);text-decoration:none;border-bottom:1px solid rgba(105,142,255,.3)}
a:hover{color:#9db4ff;border-bottom-color:#9db4ff}
.layout{display:grid;grid-template-columns:300px minmax(0,1fr);min-height:100vh}
nav.toc{position:sticky;top:0;height:100vh;overflow-y:auto;background:#0d0d12;border-right:1px solid var(--line);
padding:26px 18px 40px}
.brand{display:flex;align-items:center;gap:10px;margin-bottom:6px}
.knobs{display:flex;gap:6px}
.knobs span{width:14px;height:14px;border-radius:50%;display:inline-block;box-shadow:inset 0 -2px 0 rgba(0,0,0,.35)}
.k1{background:var(--blue)}.k2{background:var(--green)}.k3{background:var(--white)}.k4{background:var(--orange)}
.brand b{font-family:var(--mono);font-size:12px;letter-spacing:.14em;color:var(--dim);text-transform:uppercase}
nav.toc .toc-title{font-family:var(--mono);font-size:11px;color:var(--dim);letter-spacing:.12em;text-transform:uppercase;
margin:22px 0 10px}
nav.toc ol{list-style:none;margin:0;padding:0;counter-reset:sec}
nav.toc li{margin:0}
nav.toc a{display:block;border:0;color:#c9c6d8;font-size:13.5px;line-height:1.35;padding:6px 10px;border-radius:6px;
border-left:2px solid transparent}
nav.toc li.l2>a{counter-increment:sec}
nav.toc li.l2>a::before{content:counter(sec,decimal-leading-zero);font-family:var(--mono);font-size:11px;color:var(--dim);
margin-right:8px}
nav.toc li.l3>a{padding-left:34px;font-size:12.5px;color:var(--dim)}
nav.toc a:hover{background:var(--panel2);color:var(--white)}
nav.toc a.active{background:var(--panel2);color:var(--white);border-left-color:var(--green)}
main{padding:56px 64px 120px;max-width:1080px}
h1{font-size:44px;line-height:1.12;margin:6px 0 28px;letter-spacing:-.02em;font-weight:750}
h1::after{content:"";display:block;width:132px;height:5px;margin-top:20px;border-radius:3px;
background:linear-gradient(90deg,var(--blue) 0 25%,var(--green) 25% 50%,var(--white) 50% 75%,var(--orange) 75% 100%)}
.meta{font-family:var(--mono);font-size:12px;color:var(--dim);letter-spacing:.06em;text-transform:uppercase;margin-bottom:8px}
p.bluf{font-size:18px;line-height:1.7;background:var(--panel);border:1px solid var(--line);border-left:4px solid var(--green);
padding:22px 26px;border-radius:10px;color:#f1eff8}
h2{font-size:28px;line-height:1.25;margin:72px 0 18px;padding-top:18px;border-top:1px solid var(--line);letter-spacing:-.01em}
h2 .num{font-family:var(--mono);font-size:14px;color:var(--green);display:block;margin-bottom:6px;letter-spacing:.1em}
h3{font-size:20px;margin:40px 0 12px;color:#f3f1fb}
h3::before{content:"";display:inline-block;width:9px;height:9px;border-radius:50%;background:var(--blue);margin-right:10px;
vertical-align:middle}
p{margin:0 0 18px}
strong{color:var(--white);font-weight:650}
code{font-family:var(--mono);font-size:.86em;background:#1b1b25;border:1px solid #2a2a38;padding:1px 5px;border-radius:4px;
color:#d7dcff;word-break:break-word}
pre.code{background:#0e0e14;border:1px solid var(--line);border-radius:10px;padding:18px 20px;overflow-x:auto;margin:22px 0;
position:relative;box-shadow:inset 0 1px 0 rgba(255,255,255,.03)}
pre.code::before{content:"";position:absolute;top:12px;right:14px;width:48px;height:8px;
background:radial-gradient(circle at 4px 4px,var(--blue) 3.5px,transparent 4px),radial-gradient(circle at 17px 4px,var(--green) 3.5px,transparent 4px),
radial-gradient(circle at 30px 4px,var(--white) 3.5px,transparent 4px),radial-gradient(circle at 43px 4px,var(--orange) 3.5px,transparent 4px)}
pre.code code{background:none;border:0;padding:0;font-size:13px;line-height:1.6;color:#d6d4e2;white-space:pre}
.tk-c{color:#6f6c86;font-style:italic}.tk-s{color:var(--green)}.tk-k{color:var(--orange)}.tk-n{color:#ffb3b3}
.tk-p{color:#bfa6ff}.tk-f{color:var(--blue)}
.table-wrap{overflow-x:auto;margin:22px 0;border:1px solid var(--line);border-radius:10px}
table{border-collapse:collapse;width:100%;font-size:14px;line-height:1.5}
th{background:#16161f;text-align:left;font-weight:650;color:var(--white);padding:11px 14px;border-bottom:1px solid var(--line);
white-space:nowrap}
td{padding:10px 14px;border-bottom:1px solid #1d1d27;vertical-align:top}
tbody tr:nth-child(even) td{background:#0f0f15}
tbody tr:hover td{background:#171722}
table.compare th:nth-child(2){color:var(--green)}table.compare th:nth-child(3){color:var(--blue)}
table.compare th:nth-child(4){color:var(--orange)}
table.compare td:first-child{font-family:var(--mono);font-size:12.5px;color:var(--dim);white-space:nowrap}
.callout{margin:26px 0;padding:16px 20px 4px;border-radius:10px;border:1px solid var(--line);background:var(--panel)}
.callout-label{font-family:var(--mono);font-size:11.5px;text-transform:uppercase;letter-spacing:.14em;margin-bottom:6px;
display:flex;align-items:center;gap:8px}
.callout-label::before{content:"";width:10px;height:10px;border-radius:50%}
.callout.verified{border-left:4px solid var(--blue);background:linear-gradient(90deg,rgba(105,142,255,.09),var(--panel) 40%)}
.callout.verified .callout-label{color:var(--blue)}.callout.verified .callout-label::before{background:var(--blue)}
.callout.gotcha{border-left:4px solid var(--orange);background:linear-gradient(90deg,rgba(255,66,63,.09),var(--panel) 40%)}
.callout.gotcha .callout-label{color:var(--orange)}.callout.gotcha .callout-label::before{background:var(--orange)}
.callout p{font-size:15.5px}
figure.diagram{margin:30px 0;background:#0d0d12;border:1px solid var(--line);border-radius:12px;padding:18px 18px 12px}
figure.diagram svg{width:100%;height:auto;display:block}
figcaption{font-size:13px;color:var(--dim);margin-top:10px;padding-top:10px;border-top:1px dashed var(--line)}
.top-link{position:fixed;right:22px;bottom:22px;background:var(--panel2);border:1px solid var(--line);color:var(--txt);
font-family:var(--mono);font-size:12px;padding:8px 12px;border-radius:20px}
.menu-btn{display:none}
@media (max-width:980px){.layout{grid-template-columns:1fr}
nav.toc{position:fixed;z-index:20;width:290px;transform:translateX(-100%);transition:transform .2s;box-shadow:0 0 40px #000}
nav.toc.open{transform:none}
.menu-btn{display:block;position:fixed;top:14px;left:14px;z-index:30;background:var(--panel2);color:var(--txt);
border:1px solid var(--line);border-radius:8px;padding:7px 11px;font-family:var(--mono);font-size:12px}
main{padding:64px 22px 100px}h1{font-size:32px}}
@media print{nav.toc,.menu-btn,.top-link{display:none}.layout{display:block}body{background:#fff;color:#000}}
"""

JS = r"""
(function(){var links=[].slice.call(document.querySelectorAll('nav.toc a'));var map={};
links.forEach(function(a){map[a.getAttribute('href').slice(1)]=a;});
var heads=[].slice.call(document.querySelectorAll('main h2[id],main h3[id]'));
function onScroll(){var y=window.scrollY+120,cur=null;for(var i=0;i<heads.length;i++){if(heads[i].offsetTop<=y)cur=heads[i];}
links.forEach(function(a){a.classList.remove('active');});if(cur&&map[cur.id]){map[cur.id].classList.add('active');}}
window.addEventListener('scroll',onScroll,{passive:true});onScroll();
var nav=document.querySelector('nav.toc'),btn=document.querySelector('.menu-btn');
btn.addEventListener('click',function(){nav.classList.toggle('open');});
links.forEach(function(a){a.addEventListener('click',function(){nav.classList.remove('open');});});})();
"""


def page(title, toc, body):
    items = []
    for lvl, sid, txt in toc:
        items.append(f'<li class="l{lvl}"><a href="#{sid}">{inline(txt)}</a></li>')
    # number h2s in body
    n = [0]

    def num(m):
        n[0] += 1
        return f'<h2 id="{m.group(1)}"><span class="num">{n[0]:02d}</span>'

    body = re.sub(r'<h2 id="([^"]+)">', num, body)
    plain_title = re.sub(r"<[^>]+>", "", inline(title))
    return f"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>{plain_title}</title><style>{CSS}</style></head>
<body><button class="menu-btn" aria-label="Contents">☰ contents</button>
<div class="layout"><nav class="toc" aria-label="Table of contents">
<div class="brand"><div class="knobs"><span class="k1"></span><span class="k2"></span><span class="k3"></span><span class="k4"></span></div><b>research report</b></div>
<div class="toc-title">Contents</div><ol><li class="l0"><a href="#top">Bottom line</a></li>{''.join(items)}</ol></nav>
<main><div class="meta">OP-1 custom firmware · Opus plugin manager · November 2026</div>
{body}
</main></div><a class="top-link" href="#top">↑ top</a><script>{JS}</script></body></html>
"""


def main():
    src, dst = sys.argv[1], sys.argv[2]
    with open(src, encoding="utf-8") as f:
        md = f.read()
    title, toc, body = convert(md)
    with open(dst, "w", encoding="utf-8") as f:
        f.write(page(title, toc, body))
    print("wrote", dst, len(toc), "toc entries")


if __name__ == "__main__":
    main()
