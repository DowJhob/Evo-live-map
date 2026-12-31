// Evo Live Map desktop shell.
// Starts livemap-core (the C++ engine) from the "core" folder next to this exe,
// relays its JSON lines to every window as "core" events, and opens pop-out map windows.
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use std::io::{BufRead, BufReader, Write};
use std::process::{Child, ChildStdin, Command, Stdio};
use std::sync::Mutex;
use tauri::{AppHandle, Emitter, Manager, State, WebviewUrl, WebviewWindowBuilder, WindowEvent};

#[derive(Default)]
struct Core {
    child: Mutex<Option<Child>>,
    stdin: Mutex<Option<ChildStdin>>,
}

fn spawn_core(app: &AppHandle) -> Result<(Child, ChildStdin), String> {
    let exe = std::env::current_exe().map_err(|e| e.to_string())?;
    let dir = exe.parent().ok_or("cannot find the app folder")?.join("core");
    let core_exe = dir.join("livemap-core.exe");
    let mut cmd = Command::new(&core_exe);
    cmd.current_dir(&dir)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::null());
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        cmd.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    let mut child = cmd
        .spawn()
        .map_err(|e| format!("could not start {}: {}", core_exe.display(), e))?;
    let stdout = child.stdout.take().ok_or("no output pipe from the core")?;
    let stdin = child.stdin.take().ok_or("no input pipe to the core")?;
    let handle = app.clone();
    std::thread::spawn(move || {
        for line in BufReader::new(stdout).lines() {
            match line {
                Ok(l) => {
                    let _ = handle.emit("core", l);
                }
                Err(_) => break,
            }
        }
        let _ = handle.emit("core", String::from("{\"type\":\"coreExit\"}"));
    });
    Ok((child, stdin))
}

#[tauri::command]
fn core_start(app: AppHandle, core: State<'_, Core>) -> Result<(), String> {
    let mut child = core.child.lock().unwrap();
    if child.is_some() {
        return Ok(());
    }
    let (c, stdin) = spawn_core(&app)?;
    *core.stdin.lock().unwrap() = Some(stdin);
    *child = Some(c);
    Ok(())
}

#[tauri::command]
fn core_send(line: String, core: State<'_, Core>) -> Result<(), String> {
    let mut guard = core.stdin.lock().unwrap();
    let stdin = guard.as_mut().ok_or("the core is not running")?;
    stdin.write_all(line.as_bytes()).map_err(|e| e.to_string())?;
    stdin.write_all(b"\n").map_err(|e| e.to_string())?;
    stdin.flush().map_err(|e| e.to_string())
}

// async: creating a window from a synchronous command can deadlock on Windows
#[tauri::command]
async fn open_map_window(app: AppHandle, index: u32, title: String) -> Result<(), String> {
    let label = format!("map-{}", index);
    if let Some(w) = app.get_webview_window(&label) {
        let _ = w.set_focus();
        return Ok(());
    }
    let script = format!("window.__MAP_INDEX__ = {};", index);
    WebviewWindowBuilder::new(&app, &label, WebviewUrl::App("index.html".into()))
        .title(title)
        .inner_size(820.0, 560.0)
        .min_inner_size(420.0, 260.0)
        .initialization_script(&script)
        .build()
        .map_err(|e| e.to_string())?;
    Ok(())
}

fn main() {
    tauri::Builder::default()
        .manage(Core::default())
        .invoke_handler(tauri::generate_handler![core_start, core_send, open_map_window])
        .on_window_event(|window, event| {
            if let WindowEvent::Destroyed = event {
                let label = window.label().to_string();
                if let Some(idx) = label.strip_prefix("map-") {
                    if let Ok(i) = idx.parse::<u32>() {
                        let _ = window.app_handle().emit("popout-closed", i);
                    }
                } else if label == "main" {
                    if let Some(mut c) = window.state::<Core>().child.lock().unwrap().take() {
                        let _ = c.kill();
                    }
                    window.app_handle().exit(0);
                }
            }
        })
        .run(tauri::generate_context!())
        .expect("error while running Evo Live Map");
}
