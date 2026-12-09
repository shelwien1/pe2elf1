// cli: run(), included by komla-jpeg.cpp inside namespace kj.

void run(Slice<String> args) {
  String cmd = cli_to_str(args[0]).value_or("");
  if( cmd!="c"&&cmd!="d" ) {
    fail(String("unknown command\n\n")+USAGE);
  }
  Option<u8> mode;
  bool test = false;
  bool flat = false;
  bool opts = true;
  Vec<String> pos;
  for( usize ai = 1; ai<args.size(); ai++ ) {
    const String& a = args[ai];
    Option<String> as = cli_to_str(a);
    if( as&&*as=="--"&&opts ) {
      opts = false;
    } else if( as&&opts&&as->size()>1&&(*as)[0]=='-' ) {
      const String& s = *as;
      u8 m;
      // (C++: compression levels; the Rust tool's -f, -s, -m)
      if( s=="-1" ) {
        m = MODE_FAST;
      } else if( s=="-2" ) {
        m = MODE_STRONG;
      } else if( s=="-3" ) {
        m = MODE_JPEG;
      } else if( s=="-t"&&cmd=="c" ) {
        test = true;
        continue;
      } else if( s=="-z"&&cmd=="c" ) {
        // (C++ only)
        flat = true;
        continue;
      } else {
        fail("unknown option "+s+"\n\n"+USAGE);
      }
      // cmd != "c" || mode.replace(m).is_some()
      bool bad = cmd!="c";
      if( !bad ) {
        bad = mode.has_value();
        mode = m;
      }
      if( bad ) {
        fail(s+": one level option, with c only\n\n"+USAGE);
      }
    } else {
      pos.push_back(a);
    }
  }
  if( pos.size()!=2 ) {
    fail(String("expected <input> <output>\n\n")+USAGE);
  }
  const String& input = pos[0];
  const String& output = pos[1];
  Vec<u8> data = cli_read(input);
  f64 t0 = cli_now();
  Vec<u8> out;
  String msg;
  if( cmd=="c" ) {
    Pair<Vec<u8>, JpegInfo> r;
    g_no_priors = flat;
    switch( mode.value_or(MODE_STRONG) ) {
    case MODE_FAST:
      r = compress_fast(data);
      break;
    case MODE_JPEG:
      r = compress(data, [](f32) {
      });
      break;
    default:
      r = compress_strong(data);
      break;
    }
    out = move(r.first);
    const JpegInfo& info = r.second;
    if( test ) {
      // decompress_with(&out).ok().as_deref() != Some(&data[..])
      bool same = false;
      if( !attempt([&] {
        Vec<u8> back = decompress_with(out);
        same = back==data;
      }) ) {
        same = false;
      }
      if( !same ) {
        fail("self-test failed: the result does not restore the input");
      }
    }
    msg = jpeg_mode(info)+", "+to_string(data.size())+" -> "+to_string(out.size())+" bytes ("+
          cli_f2(100.0*(1.0-(f64)out.size()/(f64)max<usize>(data.size(), 1)))+"% smaller)";
  } else {
    out = decompress_with(data);
    msg = to_string(out.size())+" bytes, checksum OK,";
  }
  f64 dt = cli_now()-t0;
  cli_write(output, out);
  cli_print(stdout, cli_display(input)+" -> "+cli_display(output)+": "+msg+" in "+cli_f2(dt)+"s\n", "stdout");
}
