use std::{env,path::{Path,PathBuf},process::Command};
fn run(cmd:&mut Command){let status=cmd.status().expect("failed to run build tool");assert!(status.success(),"native build failed: {cmd:?}");}
fn pkg_cflags(packages:&[&str])->Option<Vec<String>>{let out=Command::new("pkg-config").arg("--cflags").args(packages).output().ok()?;if !out.status.success(){return None}Some(String::from_utf8_lossy(&out.stdout).split_whitespace().map(str::to_owned).collect())}
fn compile(out:&Path,source:&str,flags:&[String])->PathBuf{let obj=out.join(Path::new(source).file_stem().unwrap()).with_extension("o");let mut cc=Command::new(env::var_os("CC").unwrap_or_else(||"cc".into()));cc.args(["-std=gnu11","-O2","-Wall","-Wextra","-fno-strict-aliasing"]).args(flags).args(["-c",source,"-o"]).arg(&obj);run(&mut cc);obj}
fn main(){
 let wayland=env::var_os("CARGO_FEATURE_WAYLAND").is_some();let x11=env::var_os("CARGO_FEATURE_X11").is_some();assert!(wayland!=x11,"select exactly one backend (default: wayland; alternative: --no-default-features --features x11)");
 let out=PathBuf::from(env::var_os("OUT_DIR").unwrap());let mut libs=Vec::new();let objs=if wayland{
  let flags=pkg_cflags(&["wayland-client","xkbcommon","freetype2"]).expect("install wayland, libxkbcommon, freetype2 and pkgconf development files");
  libs.extend(["wayland-client","xkbcommon","freetype"]);
  vec![compile(&out,"src/wayland.c",&flags),compile(&out,"src/raster.c",&flags)]
 }else{
  let mut flags=Vec::new();libs.extend(["X11","Xext"]);if let Some(mut f)=pkg_cflags(&["xft"]){flags.push("-DTC_XFT".into());flags.append(&mut f);libs.push("Xft");}
  vec![compile(&out,"src/x11.c",&flags)]
 };
 let archive=out.join("libtcgui.a");let _=std::fs::remove_file(&archive);run(Command::new(env::var_os("AR").unwrap_or_else(||"ar".into())).arg("crs").arg(&archive).args(objs));
 println!("cargo:rustc-link-search=native={}",out.display());println!("cargo:rustc-link-lib=static=tcgui");for lib in libs{println!("cargo:rustc-link-lib={lib}");}
 for f in ["src/wayland.c","src/layer_shell.h","src/presentation.h","src/raster.c","src/raster.h","src/x11.c","build.rs"]{println!("cargo:rerun-if-changed={f}");}
 for v in ["CC","AR","PKG_CONFIG_PATH"]{println!("cargo:rerun-if-env-changed={v}");}
}
