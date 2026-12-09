//! Native Messaging: one bounded JSON string per native-endian u32 frame.
//! No listening socket, no credentials from the website, no remote access.
use super::{Bus,parse,enc,LIMIT};
use std::{io::{self,Read,Write},fs,env,path::PathBuf,os::unix::{fs::PermissionsExt,net::UnixStream},sync::{Arc,Mutex,mpsc},thread,time::Duration};

const HOST: &str = "org.trueconf_desktop.bridge";
const ID: &str = include_str!("../extension-id.txt");
fn extension_id() -> &'static str { ID.trim() }
pub fn expected_origin() -> String { format!("chrome-extension://{}/", extension_id()) }
fn json_string(s:&str)->String {
    let mut out=String::from("\"");
    for c in s.chars(){ match c {'"'=>out.push_str("\\\""),'\\'=>out.push_str("\\\\"),'\n'=>out.push_str("\\n"),'\r'=>out.push_str("\\r"),'\t'=>out.push_str("\\t"),c if c.is_control()=>{use std::fmt::Write;let _=write!(out,"\\u{:04x}",c as u32);},c=>out.push(c)}}
    out.push('"');out
}
// Wire bodies are strictly ASCII (all user strings are percent-encoded).
fn parse_string(data:&[u8])->io::Result<String>{
    let data=std::str::from_utf8(data).map_err(|_|invalid())?.trim().as_bytes();
    if data.len()<2||data[0]!=b'"'||data[data.len()-1]!=b'"'{return Err(invalid())}
    let mut out=String::with_capacity(data.len());let mut i=1;let end=data.len()-1;
    while i<end {let b=data[i];i+=1;match b {
        b'\\'=>{if i>=end{return Err(invalid())}let c=data[i];i+=1;match c {b't'=>out.push('\t'),b'n'=>out.push('\n'),b'r'=>out.push('\r'),b'"'=>out.push('"'),b'\\'=>out.push('\\'),b'/'=>out.push('/'),b'u'=>{if i+4>end{return Err(invalid())}let s=std::str::from_utf8(&data[i..i+4]).map_err(|_|invalid())?;let n=u8::from_str_radix(s,16).map_err(|_|invalid())?;if n>127{return Err(invalid())}out.push(n as char);i+=4;},_=>return Err(invalid())}},
        0x20..=0x7e if b!=b'"'=>out.push(b as char),_=>return Err(invalid())}}
    Ok(out)
}
fn invalid()->io::Error {io::Error::new(io::ErrorKind::InvalidData,"invalid Native Messaging frame")}
fn read_frame(r:&mut impl Read)->io::Result<String>{let mut h=[0;4];r.read_exact(&mut h)?;let n=u32::from_ne_bytes(h) as usize;if n==0||n>LIMIT+32768{return Err(invalid())}let mut b=vec![0;n];r.read_exact(&mut b)?;let text=std::str::from_utf8(&b).map_err(|_|invalid())?.trim();let inner=text.strip_prefix('{').and_then(|v|v.strip_suffix('}')).ok_or_else(invalid)?;let (key,value)=inner.split_once(':').ok_or_else(invalid)?;if key.trim()!="\"body\""{return Err(invalid())}parse_string(value.as_bytes())}
fn write_frame(w:&mut impl Write,s:&str)->io::Result<()>{let s=format!("{{\"body\":{}}}",json_string(s));if s.len()>32768{return Err(invalid())}w.write_all(&(s.len() as u32).to_ne_bytes())?;w.write_all(s.as_bytes())?;w.flush()}
fn close(bus:&Arc<Mutex<Bus>>,wake:&mut UnixStream){let mut b=bus.lock().unwrap();b.closed=true;b.last=None;b.snapshot=Arc::default();b.queue.clear();b.acks.clear();drop(b);let _=wake.write(&[1]);}

pub fn start(bus:Arc<Mutex<Bus>>,mut wake:UnixStream)->io::Result<()> {
    wake.set_nonblocking(true)?;
    // Only announce readiness once graphical backend initialization succeeded.
    write_frame(&mut io::stdout().lock(), "H\tready")?;
    let (tx,rx)=mpsc::channel::<()>();bus.lock().unwrap().signal=Some(tx);
    let b2=bus.clone();let mut w2=wake.try_clone()?;
    thread::Builder::new().name("native-output".into()).stack_size(256*1024).spawn(move||{
        let stdout=io::stdout();let mut out=stdout.lock();
        while rx.recv().is_ok(){loop{
            let command={let mut b=b2.lock().unwrap();if b.closed{return}let session=b.snapshot.session.clone();let mut c=None;while let Some(v)=b.queue.pop_front(){if v.session==session&&v.created.elapsed()<Duration::from_secs(25){c=Some(v);break}}c};
            let Some(c)=command else {break};
            let body=format!("K\t{}\t{}\t{}\t{}\t{}",c.id,enc(&c.session),c.action,enc(&c.chat),enc(&c.text));
            if write_frame(&mut out,&body).is_err(){close(&b2,&mut w2);return}
        }}
    })?;
    thread::Builder::new().name("native-input".into()).stack_size(256*1024).spawn(move||{
        let stdin=io::stdin();let mut input=stdin.lock();
        while let Ok(raw)=read_frame(&mut input){
            if raw=="O" {let mut b=bus.lock().unwrap();let notify=b.last.is_some();b.last=None;b.snapshot=Arc::default();b.queue.clear();b.acks.clear();drop(b);if notify{let _=wake.write(&[1]);}continue;}
            if let Some((snapshot,ack))=parse(&raw){
                if snapshot.session.is_empty(){continue}
                // Only this reader publishes snapshots. Compare large histories outside the mutex.
                let (old,online)={let b=bus.lock().unwrap();if b.closed{break}(b.snapshot.clone(),b.last.is_some())};
                let changed=!online||old.as_ref()!=&snapshot;let notify=changed||ack.is_some();
                let next=if changed{Some(Arc::new(snapshot))}else{None};
                let mut b=bus.lock().unwrap();if b.closed{break}
                if let Some(next)=next{if b.snapshot.session!=next.session{b.queue.clear();b.acks.clear();}b.snapshot=next;}
                b.last=Some(std::time::Instant::now());if let Some(ack)=ack{if b.acks.len()>=64{b.acks.pop_front();}b.acks.push_back(ack);}drop(b);drop(old);
                if notify{let _=wake.write(&[1]);}
            }
        }close(&bus,&mut wake);
    })?;
    Ok(())
}

pub fn install()->io::Result<()> {
    let home=PathBuf::from(env::var_os("HOME").ok_or_else(||io::Error::new(io::ErrorKind::NotFound,"HOME"))?);
    let config=env::var_os("XDG_CONFIG_HOME").map(PathBuf::from).unwrap_or_else(||home.join(".config"));
    let data=env::var_os("XDG_DATA_HOME").map(PathBuf::from).unwrap_or_else(||home.join(".local/share"));
    let dir=data.join("trueconf-desktop");fs::create_dir_all(&dir)?;fs::set_permissions(&dir,fs::Permissions::from_mode(0o700))?;
    let path=dir.join("trueconf-desktop");let exe=env::current_exe()?.canonicalize()?;
    if path.canonicalize().ok().as_ref()!=Some(&exe){let tmp=dir.join(format!("trueconf-desktop.{}.tmp",std::process::id()));fs::copy(&exe,&tmp)?;fs::set_permissions(&tmp,fs::Permissions::from_mode(0o700))?;fs::rename(tmp,&path)?;}
    let path=path.canonicalize()?;let path=path.to_str().ok_or_else(invalid)?;
    let manifest=format!("{{\n  \"name\": {},\n  \"description\": \"TrueConf Desktop local overlay\",\n  \"path\": {},\n  \"type\": \"stdio\",\n  \"allowed_origins\": [{}]\n}}\n",json_string(HOST),json_string(path),json_string(&expected_origin()));
    for browser in ["chromium","google-chrome","BraveSoftware/Brave-Browser"] {
        let d=config.join(browser).join("NativeMessagingHosts");fs::create_dir_all(&d)?;let dest=d.join(format!("{HOST}.json"));let tmp=d.join(format!("{HOST}.{}.tmp",std::process::id()));fs::write(&tmp,&manifest)?;fs::rename(tmp,&dest)?;println!("Registered: {}",dest.display());
    }
    println!("Extension ID: {}\nInstall the provided CRX using the browser's normal installation flow.",extension_id());Ok(())
}
#[cfg(test)] mod tests {use super::*;#[test]fn framing(){let s="K\t1\t%20\tolder\t%25\t";let mut buf=Vec::new();write_frame(&mut buf,s).unwrap();assert_eq!(read_frame(&mut &buf[..]).unwrap(),s);}#[test]fn reject_non_string(){assert!(parse_string(b"{}").is_err());assert!(parse_string(b"\"a\"b\"").is_err());}}
