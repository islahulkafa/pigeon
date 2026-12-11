#include "web/web_share_html.hpp"

#include "core/encoding.hpp"
#include "web/http_codec.hpp"

#include <format>

namespace pigeon {

namespace detail {

std::string RenderPageShell(std::string_view title, std::string_view body) {
    return std::format(R"(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>{}</title>
<style>
:root{{--bg:#f4f5f7;--surface:#ffffff;--elev:#eef0f4;--border:#dcdfe6;--fg:#17191c;--muted:#5e646e;--accent:#2a72da;--accent-fg:#ffffff;--ok:#1f883d;--err:#cf222e}}
@media(prefers-color-scheme:dark){{:root{{--bg:#121316;--surface:#1b1d22;--elev:#23262d;--border:#2f333d;--fg:#eef0f4;--muted:#9aa1ad;--accent:#4c8ef0;--accent-fg:#ffffff;--ok:#3fb950;--err:#f85149}}}}
*{{box-sizing:border-box}}
body{{margin:0;padding:24px 16px;font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;background:var(--bg);color:var(--fg);line-height:1.45}}
.wrap{{max-width:560px;margin:0 auto}}
.card{{background:var(--surface);border:1px solid var(--border);border-radius:12px;padding:20px}}
h1{{margin:0 0 4px;font-size:20px;font-weight:600}}
.sub{{margin:0 0 18px;font-size:13px;color:var(--muted)}}
.btn{{display:inline-flex;align-items:center;justify-content:center;gap:6px;padding:9px 14px;border-radius:8px;border:1px solid var(--border);background:var(--elev);color:var(--fg);font-size:13px;font-weight:500;text-decoration:none;cursor:pointer}}
.btn-pri{{background:var(--accent);border-color:var(--accent);color:var(--accent-fg)}}
.btn-full{{width:100%}}
.row{{display:flex;align-items:center;justify-content:space-between;gap:12px;padding:11px 0;border-top:1px solid var(--border)}}
.row:first-child{{border-top:0}}
.fname{{font-size:14px;font-weight:500;word-break:break-word}}
.fsize{{font-size:12px;color:var(--muted);font-family:ui-monospace,Consolas,monospace}}
.drop{{border:2px dashed var(--border);border-radius:10px;padding:28px 16px;text-align:center;background:var(--elev);cursor:pointer;transition:border-color .15s}}
.drop.over{{border-color:var(--accent)}}
input[type=password],input[type=text]{{width:100%;padding:10px 12px;border-radius:8px;border:1px solid var(--border);background:var(--bg);color:var(--fg);font-size:16px;letter-spacing:4px;text-align:center;margin-bottom:12px}}
.bar{{height:6px;background:var(--elev);border-radius:3px;overflow:hidden;margin-top:6px}}
.fill{{height:100%;background:var(--accent);width:0%;transition:width .1s}}
.err{{color:var(--err);font-size:13px;margin-top:8px}}
.ok{{color:var(--ok);font-size:13px}}
</style>
</head>
<body><div class="wrap"><div class="card">{}</div></div></body>
</html>)",
                       HtmlEscape(title), body);
}

} // namespace detail

std::string RenderPinPage(std::string_view device_name, std::string_view token, bool bad_pin) {
    const std::string err_html = bad_pin ? "<div class=\"err\">Incorrect PIN</div>" : "";
    const std::string body = std::format(
        "<h1>{}</h1>"
        "<p class=\"sub\">Enter the 4-digit PIN</p>"
        "<form method=\"post\" action=\"/{}/auth\">"
        "<input type=\"password\" name=\"pin\" inputmode=\"numeric\" maxlength=\"8\" "
        "placeholder=\"0000\" autofocus required>"
        "<button class=\"btn btn-pri btn-full\" type=\"submit\">Unlock</button>{}"
        "</form>",
        HtmlEscape(device_name), HtmlEscape(token), err_html);
    return detail::RenderPageShell("Pigeon Web Share", body);
}

std::string RenderSendPage(std::string_view device_name, std::string_view token,
                           std::span<const WebShareFileView> files) {
    std::uint64_t total_bytes = 0;
    std::string rows_html;
    for (std::size_t i = 0; i < files.size(); ++i) {
        total_bytes += files[i].size;
        rows_html += std::format(
            "<div class=\"row\">"
            "<div><div class=\"fname\">{}</div><div class=\"fsize\">{}</div></div>"
            "<a class=\"btn\" href=\"/{}/file/{}\">Download</a>"
            "</div>",
            HtmlEscape(files[i].name), FormatBytes(files[i].size), HtmlEscape(token), i);
    }
    std::string zip_btn;
    if (files.size() > 1U) {
        zip_btn = std::format(
            "<div style=\"margin-bottom:14px\">"
            "<a class=\"btn btn-pri btn-full\" href=\"/{}/download-all.zip\">Download all (.zip)</a>"
            "</div>",
            HtmlEscape(token));
    }
    const std::string body = std::format(
        "<h1>{}</h1>"
        "<p class=\"sub\">{} &middot; {}</p>"
        "{}<div>{}</div>",
        HtmlEscape(device_name), FormatCount(files.size(), "file", "files"),
        FormatBytes(total_bytes), zip_btn, rows_html);
    return detail::RenderPageShell("Pigeon Web Share", body);
}

std::string RenderReceivePage(std::string_view device_name, std::string_view token) {
    const std::string body = std::format(
        "<h1>Send to {}</h1>"
        "<div id=\"dz\" class=\"drop\">"
        "<div>Drop files or tap to upload</div>"
        "<input id=\"fi\" type=\"file\" multiple style=\"display:none\">"
        "</div>"
        "<div id=\"list\" style=\"margin-top:14px\"></div>"
        "<script>"
        "const dz=document.getElementById('dz'),fi=document.getElementById('fi'),"
        "list=document.getElementById('list');"
        "dz.onclick=()=>fi.click();"
        "dz.ondragover=e=>{{e.preventDefault();dz.classList.add('over')}};"
        "dz.ondragleave=()=>dz.classList.remove('over');"
        "dz.ondrop=e=>{{e.preventDefault();dz.classList.remove('over');send(e.dataTransfer.files)}};"
        "fi.onchange=()=>{{send(fi.files);fi.value=''}};"
        "function send(files){{for(const f of files)uploadOne(f)}}"
        "function uploadOne(f){{"
        "const r=document.createElement('div');r.className='row';"
        "const l=document.createElement('div');l.style.flex='1';"
        "const n=document.createElement('div');n.className='fname';n.textContent=f.name;"
        "const s=document.createElement('div');s.className='fsize';s.textContent='Uploading...';"
        "const bar=document.createElement('div');bar.className='bar';"
        "const fill=document.createElement('div');fill.className='fill';bar.appendChild(fill);"
        "l.append(n,s,bar);r.appendChild(l);list.prepend(r);"
        "const x=new XMLHttpRequest();"
        "x.open('POST','/{}/upload?name='+encodeURIComponent(f.name));"
        "x.upload.onprogress=e=>{{if(e.lengthComputable){{const p=Math.round(e.loaded*100/e.total);"
        "fill.style.width=p+'%';s.textContent=p+'%'}}}};"
        "x.onload=()=>{{if(x.status>=200&&x.status<300){{fill.style.width='100%';s.className='ok';"
        "s.textContent='Sent'}}else{{s.className='err';s.textContent='Failed ('+x.status+')'}}}};"
        "x.onerror=()=>{{s.className='err';s.textContent='Network error'}};"
        "x.send(f);}}"
        "</script>",
        HtmlEscape(device_name), HtmlEscape(token));
    return detail::RenderPageShell("Send to Pigeon", body);
}

} // namespace pigeon
