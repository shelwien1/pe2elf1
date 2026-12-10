// jmodel.inc -- the coefficients of a JPEG part (stub: two plain bytes each)
template <int f_DEC, class LV>
struct JModel : Model<f_DEC, LV> {
  static constexpr int ENC = f_DEC == 0;
  void Init() { Model<f_DEC, LV>::Init(); }
  void Quit() { Model<f_DEC, LV>::Quit(); }
  template <class JI>
  void code_jpeg(const JI& ji, short** pl) {
    for (int c = 0; c < ji.nc; c++) {
      size_t n = (size_t)ji.pw[c] * ji.ph[c] * 64;
      short* p = pl[c];
      for (size_t i = 0; i < n; i++) {
        u32 v = ENC ? (u16)p[i] : 0;
        v = this->plain_byte(v & 255) | this->plain_byte(v >> 8) << 8;
        if (!ENC) p[i] = (short)(u16)v;
      }
    }
  }
};
