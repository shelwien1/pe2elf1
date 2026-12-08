#!/usr/bin/env python3
"""Builds the hybrid crate's src/main.rs: the Rust komla-jpeg with hooks that route selected
codec entry points to the C++ port (env KJ_CPP=bytecm,lite,bytes,fast,strong,max or all)."""
import re, sys
src, dst = sys.argv[1], sys.argv[2]
t = open(src).read()
hooks = [
    (r'fn encode\(data: &\[u8\]\) -> Vec<u8> \{', 'if hy::on("bytecm") { return hy::bytes_enc(0, data); }'),
    (r'fn decode\(data: &\[u8\], n: usize\) -> Result<Vec<u8>, String> \{', 'if hy::on("bytecm") { return hy::bytes_dec(0, data, n); }'),
    (r'fn encode_lite\(data: &\[u8\]\) -> Vec<u8> \{', 'if hy::on("lite") { return hy::bytes_enc(1, data); }'),
    (r'fn decode_lite\(data: &\[u8\], n: usize\) -> Result<Vec<u8>, String> \{', 'if hy::on("lite") { return hy::bytes_dec(1, data, n); }'),
    (r'fn encode_bytes\(data: &\[u8\]\) -> Vec<u8> \{', 'if hy::on("bytes") { return hy::bytes_enc(2, data); }'),
    (r'fn decode_bytes\(c: &\[u8\], n: usize\) -> Result<Vec<u8>, String> \{', 'if hy::on("bytes") { return hy::bytes_dec(2, c, n); }'),
    (r'fn f_encode_stripe\(planes: &mut \[&mut \[i16\]\], g: &Geometry\) -> Option<\(Vec<u8>, Vec<u8>\)> \{', 'if hy::on("fast") { return hy::stripe_enc(0, planes, g); }'),
    (r'fn s_encode_stripe\(planes: &mut \[&mut \[i16\]\], g: &Geometry\) -> Option<\(Vec<u8>, Vec<u8>\)> \{', 'if hy::on("strong") { return hy::stripe_enc(1, planes, g); }'),
    (r'fn f_decode_stripe\(rans: &\[u8\], raw: &\[u8\], planes: &mut \[&mut \[i16\]\], g: &Geometry, (mut )?emit: impl FnMut\(usize, &\[&mut \[i16\]\]\) -> Result<\(\), String>\) -> Result<\(\), String> \{', 'if hy::on("fast") { return hy::stripe_dec(0, rans, raw, planes, g, emit); }'),
    (r'fn s_decode_stripe\(rans: &\[u8\], raw: &\[u8\], planes: &mut \[&mut \[i16\]\], g: &Geometry, (mut )?emit: impl FnMut\(usize, &\[&mut \[i16\]\]\) -> Result<\(\), String>\) -> Result<\(\), String> \{', 'if hy::on("strong") { return hy::stripe_dec(1, rans, raw, planes, g, emit); }'),
    (r'fn m_encode_stripe\(blob: &\[u8\], k: usize, coefs: &\[i16\], progress: &mut dyn FnMut\(f32\)\) -> Result<Vec<u8>, String> \{', 'if hy::on("max") { let _ = progress; return hy::m_enc(blob, k, coefs); }'),
    (r'fn m_decode_stripe\(blob: &\[u8\], k: usize, data: &\[u8\], progress: &mut dyn FnMut\(f32\)\) -> Result<Vec<i16>, String> \{', 'if hy::on("max") { let _ = progress; return hy::m_dec(blob, k, data); }'),
]
for pat, body in hooks:
    t, n = re.subn(pat, lambda m: m.group(0) + '\n    ' + body, t)
    if n != 1:
        sys.exit('hook pattern matched %d times: %s' % (n, pat))
t = t.replace('// ===== cli =====', open(sys.argv[3]).read() + '\n// ===== cli =====', 1)
open(dst, 'w').write(t)
