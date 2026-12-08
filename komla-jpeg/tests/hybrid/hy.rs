// ===== hybrid hooks (test harness only) =====
mod hy {
    use super::{Extent, Geometry};
    use std::ffi::c_void;

    #[repr(C)]
    struct KjBuf {
        p: *mut u8,
        n: usize,
    }
    impl KjBuf {
        fn new() -> KjBuf {
            KjBuf { p: std::ptr::null_mut(), n: 0 }
        }
        fn take(&mut self) -> Vec<u8> {
            let v = if self.p.is_null() { Vec::new() } else { unsafe { std::slice::from_raw_parts(self.p, self.n) }.to_vec() };
            unsafe { kj_free(self.p) };
            self.p = std::ptr::null_mut();
            v
        }
        fn take_str(&mut self) -> String {
            String::from_utf8_lossy(&self.take()).into_owned()
        }
    }
    #[repr(C)]
    struct KjExt {
        dc: u8,
        ac: u8,
        dc_w: usize,
        dc_h: usize,
        ac_w: usize,
        ac_h: usize,
    }
    #[repr(C)]
    struct KjGeom {
        rows: *const usize,
        width: *const usize,
        v: *const usize,
        ext: *const KjExt,
        q: *const [u16; 64],
        ncomp: usize,
        mcu_rows: usize,
    }
    type Emit = extern "C" fn(*mut c_void, usize) -> i32;
    extern "C" {
        fn kj_free(p: *mut u8);
        fn kj_bytes_enc(which: i32, d: *const u8, n: usize, out: *mut KjBuf);
        fn kj_bytes_dec(which: i32, d: *const u8, n: usize, len: usize, out: *mut KjBuf, err: *mut KjBuf) -> i32;
        fn kj_stripe_enc(model: i32, planes: *const *mut i16, lens: *const usize, np: usize, g: *const KjGeom, rans: *mut KjBuf, raw: *mut KjBuf) -> i32;
        fn kj_stripe_dec(model: i32, rans: *const u8, nr: usize, raw: *const u8, nw: usize, planes: *const *mut i16, lens: *const usize, np: usize, g: *const KjGeom, emit: Emit, ctx: *mut c_void, err: *mut KjBuf) -> i32;
        fn kj_m_enc(blob: *const u8, nb: usize, k: usize, coefs: *const i16, nc: usize, out: *mut KjBuf, err: *mut KjBuf) -> i32;
        fn kj_m_dec(blob: *const u8, nb: usize, k: usize, data: *const u8, nd: usize, out: *mut KjBuf, err: *mut KjBuf) -> i32;
    }

    pub fn on(name: &str) -> bool {
        static S: std::sync::OnceLock<String> = std::sync::OnceLock::new();
        S.get_or_init(|| std::env::var("KJ_CPP").unwrap_or_default()).split(',').any(|x| x == name || x == "all")
    }

    pub fn bytes_enc(which: i32, d: &[u8]) -> Vec<u8> {
        let mut out = KjBuf::new();
        unsafe { kj_bytes_enc(which, d.as_ptr(), d.len(), &mut out) };
        out.take()
    }
    pub fn bytes_dec(which: i32, d: &[u8], n: usize) -> Result<Vec<u8>, String> {
        let (mut out, mut err) = (KjBuf::new(), KjBuf::new());
        let r = unsafe { kj_bytes_dec(which, d.as_ptr(), d.len(), n, &mut out, &mut err) };
        if r != 0 {
            return Err(err.take_str());
        }
        Ok(out.take())
    }

    struct G {
        ext: Vec<KjExt>,
        g: KjGeom,
    }
    fn geom(g: &Geometry) -> Box<G> {
        let ext: Vec<KjExt> = g.ext.iter().map(|e: &Extent| KjExt { dc: e.dc as u8, ac: e.ac as u8, dc_w: e.dc_w, dc_h: e.dc_h, ac_w: e.ac_w, ac_h: e.ac_h }).collect();
        let n = g.rows.len();
        assert!(g.width.len() == n && g.v.len() == n && g.ext.len() == n && g.q.len() == n);
        let mut b = Box::new(G { ext, g: KjGeom { rows: g.rows.as_ptr(), width: g.width.as_ptr(), v: g.v.as_ptr(), ext: std::ptr::null(), q: g.q.as_ptr(), ncomp: n, mcu_rows: g.mcu_rows } });
        b.g.ext = b.ext.as_ptr();
        b
    }

    pub fn stripe_enc(model: i32, planes: &mut [&mut [i16]], g: &Geometry) -> Option<(Vec<u8>, Vec<u8>)> {
        let ptrs: Vec<*mut i16> = planes.iter_mut().map(|p| p.as_mut_ptr()).collect();
        let lens: Vec<usize> = planes.iter().map(|p| p.len()).collect();
        let gg = geom(g);
        let (mut rans, mut raw) = (KjBuf::new(), KjBuf::new());
        let r = unsafe { kj_stripe_enc(model, ptrs.as_ptr(), lens.as_ptr(), ptrs.len(), &gg.g, &mut rans, &mut raw) };
        if r == 0 {
            return None;
        }
        Some((rans.take(), raw.take()))
    }

    struct Ctx<'a> {
        f: &'a mut dyn FnMut(usize, &[&mut [i16]]) -> Result<(), String>,
        ptrs: Vec<*mut i16>,
        lens: Vec<usize>,
        err: Option<String>,
    }
    extern "C" fn tramp(ctx: *mut c_void, my: usize) -> i32 {
        let c = unsafe { &mut *(ctx as *mut Ctx) };
        let planes: Vec<&mut [i16]> = c.ptrs.iter().zip(c.lens.iter()).map(|(&p, &n)| unsafe { std::slice::from_raw_parts_mut(p, n) }).collect();
        match (c.f)(my, &planes) {
            Ok(()) => 0,
            Err(e) => {
                c.err = Some(e);
                1
            }
        }
    }

    pub fn stripe_dec(model: i32, rans: &[u8], raw: &[u8], planes: &mut [&mut [i16]], g: &Geometry, mut emit: impl FnMut(usize, &[&mut [i16]]) -> Result<(), String>) -> Result<(), String> {
        let ptrs: Vec<*mut i16> = planes.iter_mut().map(|p| p.as_mut_ptr()).collect();
        let lens: Vec<usize> = planes.iter().map(|p| p.len()).collect();
        let gg = geom(g);
        let mut ctx = Ctx { f: &mut emit, ptrs: ptrs.clone(), lens: lens.clone(), err: None };
        let mut err = KjBuf::new();
        let r = unsafe { kj_stripe_dec(model, rans.as_ptr(), rans.len(), raw.as_ptr(), raw.len(), ptrs.as_ptr(), lens.as_ptr(), ptrs.len(), &gg.g, tramp, &mut ctx as *mut Ctx as *mut c_void, &mut err) };
        let msg = err.take_str();
        if let Some(e) = ctx.err.take() {
            return Err(e);
        }
        if r != 0 {
            return Err(msg);
        }
        Ok(())
    }

    pub fn m_enc(blob: &[u8], k: usize, coefs: &[i16]) -> Result<Vec<u8>, String> {
        let (mut out, mut err) = (KjBuf::new(), KjBuf::new());
        let r = unsafe { kj_m_enc(blob.as_ptr(), blob.len(), k, coefs.as_ptr(), coefs.len(), &mut out, &mut err) };
        if r != 0 {
            return Err(err.take_str());
        }
        Ok(out.take())
    }
    pub fn m_dec(blob: &[u8], k: usize, data: &[u8]) -> Result<Vec<i16>, String> {
        let (mut out, mut err) = (KjBuf::new(), KjBuf::new());
        let r = unsafe { kj_m_dec(blob.as_ptr(), blob.len(), k, data.as_ptr(), data.len(), &mut out, &mut err) };
        if r != 0 {
            return Err(err.take_str());
        }
        let b = out.take();
        Ok(b.chunks_exact(2).map(|c| i16::from_le_bytes([c[0], c[1]])).collect())
    }
}
