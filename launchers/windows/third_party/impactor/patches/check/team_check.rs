// S2Arm：补丁 0007「Apple ID 有多个团队、没有终端时自己挑团队，不弹选单」的检查（tools/plumesign_build.py 编之前跑）。
// 上游 sign / certificates 等在多个团队时一律弹选单，启动器没给终端 → 报「IO error: not a terminal」、装机必失败（D-QH77）。核：
// ① 1 个团队：就是它，点名别的、存着别的都不影响（改前就这样）
// ② 多个、点了名（--team）且在列表里 → 点名的；点名的优先于存着的
// ③ 多个、没点名、存着的（accounts.json）在列表里 → 存着的
// ④ 多个、点名 / 存着的不在列表里 → 跳过它，不当错也不用它；再看本机有私钥的团队
// ⑤ 多个、没点名没存、本机只有一个在列表里的团队有私钥 → 那个；两个都有 → 不猜，报错
// ⑥ 都没有 → 错里带 S2A_TEAM_NOT_CHOSEN 和每个团队的名字与团队号
// ⑦ 一个团队都没有 → S2A_NO_TEAM
// ⑧ 版本号带 +s2a-team（启动器据此传 --team）
// ⑩ device 的两处选单（选手机、选 App）没有终端时报 S2A_PROMPT_NO_TERMINAL，不碰选单
// ⑨ sign 有 --team，teams_or 没有终端时不碰选单（选单只在 stderr 是终端时）
use plume_core::developer::pick_team;

fn main() {
    let mut bad = Vec::new();
    let mut ok = |cond: bool, what: &str| { println!("{} {what}", if cond { "✓" } else { "✗" }); if !cond { bad.push(what.to_string()); } };
    let t = |v: &[(&str, &str)]| v.iter().map(|(i, n)| (i.to_string(), n.to_string())).collect::<Vec<_>>();
    let k = |v: &[&str]| v.iter().map(|s| s.to_string()).collect::<Vec<_>>();
    let one = t(&[("AAAAAAAAAA", "Person")]);
    let two = t(&[("AAAAAAAAAA", "Person"), ("BBBBBBBBBB", "Company")]);
    let three = t(&[("AAAAAAAAAA", "Person"), ("BBBBBBBBBB", "Company"), ("CCCCCCCCCC", "Other")]);

    ok(pick_team(&one, Some("BBBBBBBBBB"), Some("CCCCCCCCCC"), &k(&["BBBBBBBBBB"])).as_deref() == Ok("AAAAAAAAAA"), "① 1 个团队就是它，点名 / 存着 / 私钥不影响");
    ok(pick_team(&two, Some("BBBBBBBBBB"), Some("AAAAAAAAAA"), &[]).as_deref() == Ok("BBBBBBBBBB"), "② 点名的优先于存着的");
    ok(pick_team(&two, None, Some("BBBBBBBBBB"), &k(&["AAAAAAAAAA"])).as_deref() == Ok("BBBBBBBBBB"), "③ 没点名 → 存着的，优先于有私钥的");
    ok(pick_team(&two, Some("ZZZZZZZZZZ"), Some("YYYYYYYYYY"), &k(&["AAAAAAAAAA"])).as_deref() == Ok("AAAAAAAAAA"), "④ 点名 / 存着的不在列表里 → 跳过，用有私钥的");
    ok(pick_team(&two, Some("ZZZZZZZZZZ"), Some("BBBBBBBBBB"), &[]).as_deref() == Ok("BBBBBBBBBB"), "④ 点名的不在列表里、存着的在 → 存着的");
    ok(pick_team(&two, None, None, &k(&["BBBBBBBBBB", "QQQQQQQQQQ"])).as_deref() == Ok("BBBBBBBBBB"), "⑤ 只有一个在列表里的团队有私钥 → 它");
    ok(pick_team(&three, None, None, &k(&["AAAAAAAAAA", "BBBBBBBBBB"])).is_err(), "⑤ 两个都有私钥 → 不猜");
    let e = pick_team(&two, None, None, &[]).unwrap_err();
    ok(e.contains("S2A_TEAM_NOT_CHOSEN") && e.contains("Person (AAAAAAAAAA)") && e.contains("Company (BBBBBBBBBB)"), "⑥ 都没有 → 列出每个团队");
    ok(pick_team(&[], None, None, &[]).unwrap_err().contains("S2A_NO_TEAM"), "⑦ 没有团队");

    let md = include_str!("../../../plumesign/src/commands/mod.rs");
    ok(md.contains("\"+s2a-team\""), "⑧ 版本号带 +s2a-team");
    let sg = include_str!("../../../plumesign/src/commands/sign.rs");
    ok(sg.contains("long = \"team\"") && sg.contains("teams_or(&session, args.team_id.as_deref())"), "⑨ sign 有 --team 并传下去");
    let ac = include_str!("../../../plumesign/src/commands/account.rs");
    let f = &ac[ac.find("pub async fn teams_or").unwrap_or(0)..];
    let (term, menu) = (f.find("is_terminal()"), f.find("Select::new()"));
    ok(term.is_some() && menu.is_some() && term < menu, "⑨ 选单只在有终端时");
    let dv = include_str!("../../../plumesign/src/commands/device.rs");
    for (f, what) in [("pub async fn select_device", "选手机"), ("async fn apps(", "选 App")] {
        let f = &dv[dv.find(f).unwrap_or(0)..];
        let (g, menu) = (f.find("is_terminal()"), f.find("Select::new()"));
        ok(g.is_some() && menu.is_some() && g < menu && f[g.unwrap()..menu.unwrap()].contains("return Err(no_terminal("), &format!("⑩ {what}的选单只在有终端时"));
    }
    ok(dv.contains("S2A_PROMPT_NO_TERMINAL"), "⑩ 没终端时报 S2A_PROMPT_NO_TERMINAL");

    if let Ok(exe) = std::env::var("S2A_CHECK_PLUMESIGN") {
        let out = std::process::Command::new(exe).arg("--version").output().unwrap();
        ok(String::from_utf8_lossy(&out.stdout).contains("+s2a-team"), "⑧ 编出的 plumesign --version 带 +s2a-team");
    }

    if !bad.is_empty() { eprintln!("补丁 0007 检查失败：{}", bad.join("；")); std::process::exit(1); }
    println!("补丁 0007 检查全过");
}
