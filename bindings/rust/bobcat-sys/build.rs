use std::collections::BTreeSet;
use std::env;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

const X86_TAIL_DISABLES: &[&str] = &[
    "-mno-aes",
    "-mno-pclmul",
    "-mno-vaes",
    "-mno-vpclmulqdq",
    "-mno-bmi",
    "-mno-bmi2",
    "-mno-lzcnt",
    "-mno-popcnt",
    "-mno-movbe",
    "-mno-adx",
];

const X86_BASELINE_PREFIX: &[&str] = &[
    "-march=x86-64",
    "-mno-mmx",
    "-mno-sse",
    "-mno-sse2",
    "-mno-ssse3",
    "-mno-sse4.1",
    "-mno-sse4.2",
    "-mno-avx",
    "-mno-avx2",
    "-mno-avx512f",
    "-mno-gfni",
    "-mno-fma",
    "-mno-f16c",
];

const ARM64_BASELINE_FLAGS: &[&str] = &[
    "-march=armv8-a+nosimd+nocrypto",
    "-mgeneral-regs-only",
    "-mno-outline-atomics",
];

const ARM64_NEON_FLAGS: &[&str] = &["-march=armv8-a+simd+nocrypto", "-mno-outline-atomics"];

struct SimdTu {
    rel_path: String,
    define: String,
    flags: Vec<String>,
}

fn x86_baseline_flags() -> Vec<String> {
    X86_BASELINE_PREFIX
        .iter()
        .chain(X86_TAIL_DISABLES.iter())
        .map(|s| (*s).to_string())
        .collect()
}

fn root_simd_tus(target_arch: &str) -> Vec<SimdTu> {
    let mut out = Vec::new();
    let tail = || X86_TAIL_DISABLES.iter().map(|s| (*s).to_string());
    if target_arch == "x86_64" {
        let specs: &[(&str, &str, &[&str])] = &[
            (
                "src/kernels/bobcat_kernels_ssse3.cpp",
                "BOBCAT_HAS_KERNEL_SSSE3=1",
                &[
                    "-march=x86-64",
                    "-mssse3",
                    "-mno-sse4.1",
                    "-mno-sse4.2",
                    "-mno-avx",
                    "-mno-avx2",
                    "-mno-avx512f",
                    "-mno-gfni",
                ],
            ),
            (
                "src/kernels/bobcat_kernels_avx2.cpp",
                "BOBCAT_HAS_KERNEL_AVX2=1",
                &[
                    "-march=x86-64",
                    "-mavx2",
                    "-mno-avx512f",
                    "-mno-gfni",
                    "-mno-fma",
                    "-mno-f16c",
                ],
            ),
            (
                "src/kernels/bobcat_kernels_avx2_gfni.cpp",
                "BOBCAT_HAS_KERNEL_AVX2_GFNI=1",
                &[
                    "-march=x86-64",
                    "-mavx2",
                    "-mgfni",
                    "-mno-avx512f",
                    "-mno-fma",
                    "-mno-f16c",
                ],
            ),
            (
                "src/kernels/bobcat_kernels_avx512.cpp",
                "BOBCAT_HAS_KERNEL_AVX512=1",
                &[
                    "-march=x86-64",
                    "-mavx512f",
                    "-mavx512bw",
                    "-mavx512vl",
                    "-mno-avx512dq",
                    "-mno-gfni",
                ],
            ),
            (
                "src/kernels/bobcat_kernels_avx512_gfni.cpp",
                "BOBCAT_HAS_KERNEL_AVX512_GFNI=1",
                &[
                    "-march=x86-64",
                    "-mavx512f",
                    "-mavx512bw",
                    "-mavx512vl",
                    "-mno-avx512dq",
                    "-mgfni",
                ],
            ),
        ];
        for (rel, def, prefix) in specs {
            let mut flags: Vec<String> = prefix.iter().map(|s| (*s).to_string()).collect();
            flags.extend(tail());
            out.push(SimdTu {
                rel_path: (*rel).to_string(),
                define: (*def).to_string(),
                flags,
            });
        }
    } else if target_arch == "aarch64" {
        out.push(SimdTu {
            rel_path: "src/kernels/bobcat_kernels_neon_v80.cpp".to_string(),
            define: "BOBCAT_HAS_KERNEL_NEON_V80=1".to_string(),
            flags: ARM64_NEON_FLAGS.iter().map(|s| (*s).to_string()).collect(),
        });
    }
    out
}

fn strip_cmake_line_comment(line: &str) -> &str {
    match line.find('#') {
        Some(idx) => &line[..idx],
        None => line,
    }
}

/// Parses `list(APPEND BOBCAT_CORE_SOURCES ...)` entries from `src/<mod>/sources.cmake`.
fn parse_sources_cmake(path: &Path, out: &mut Vec<String>) {
    let text = fs::read_to_string(path)
        .unwrap_or_else(|e| panic!("failed to read {}: {e}", path.display()));
    let mut cleaned = String::with_capacity(text.len());
    for line in text.lines() {
        cleaned.push_str(strip_cmake_line_comment(line));
        cleaned.push('\n');
    }
    let mut rest = cleaned.as_str();
    while let Some(pos) = rest.find("list(") {
        let after = &rest[pos + 5..];
        let Some(end) = after.find(')') else {
            break;
        };
        let body = &after[..end];
        let tokens: Vec<&str> = body.split_whitespace().collect();
        if tokens.len() >= 3 && tokens[0] == "APPEND" && tokens[1] == "BOBCAT_CORE_SOURCES" {
            for tok in &tokens[2..] {
                let unq = tok.trim_matches('"');
                if unq.ends_with(".cpp") || unq.ends_with(".c") {
                    out.push(unq.to_string());
                }
            }
        }
        rest = &after[end + 1..];
    }
}

/// Parses `bobcat_add_simd_tu(...)` calls inside arch-guarded blocks from `src/<mod>/simd.cmake`.
fn parse_simd_cmake(path: &Path, target_arch: &str, out: &mut Vec<SimdTu>) {
    let text = fs::read_to_string(path)
        .unwrap_or_else(|e| panic!("failed to read {}: {e}", path.display()));
    let mut active = true;
    let mut in_call = false;
    let mut call_buf = String::new();

    for raw_line in text.lines() {
        let line = strip_cmake_line_comment(raw_line).trim();
        if line.is_empty() {
            continue;
        }
        if !in_call {
            if line.starts_with("if(") || line.starts_with("elseif(") {
                if line.contains("x86_64") || line.contains("AMD64") {
                    active = target_arch == "x86_64";
                } else if line.contains("aarch64") || line.contains("arm64") {
                    active = target_arch == "aarch64";
                } else {
                    active = false;
                }
                continue;
            }
            if line.starts_with("else(") {
                active = false;
                continue;
            }
            if line.starts_with("endif(") {
                active = true;
                continue;
            }
            if let Some(pos) = line.find("bobcat_add_simd_tu(") {
                in_call = true;
                call_buf.clear();
                call_buf.push_str(&line[pos + "bobcat_add_simd_tu(".len()..]);
                if let Some(end) = call_buf.find(')') {
                    let body = call_buf[..end].to_string();
                    in_call = false;
                    if active {
                        push_simd_tu_from_body(&body, out);
                    }
                } else {
                    call_buf.push(' ');
                }
            }
        } else if let Some(end) = line.find(')') {
            call_buf.push_str(&line[..end]);
            let body = call_buf.clone();
            in_call = false;
            if active {
                push_simd_tu_from_body(&body, out);
            }
        } else {
            call_buf.push_str(line);
            call_buf.push(' ');
        }
    }
}

fn push_simd_tu_from_body(body: &str, out: &mut Vec<SimdTu>) {
    let tokens: Vec<&str> = body.split_whitespace().collect();
    if tokens.len() < 4 {
        return;
    }
    let rel_path = tokens[1].trim_matches('"').to_string();
    let def_name = tokens[2].trim_matches('"');
    let define = if def_name.contains('=') {
        def_name.to_string()
    } else {
        format!("{def_name}=1")
    };
    let mut flags = Vec::new();
    for tok in &tokens[3..] {
        let t = tok.trim_matches('"');
        if t == "${BOBCAT_X86_TAIL_DISABLES}" {
            flags.extend(X86_TAIL_DISABLES.iter().map(|s| (*s).to_string()));
        } else if !t.is_empty() {
            flags.push(t.to_string());
        }
    }
    out.push(SimdTu {
        rel_path,
        define,
        flags,
    });
}

fn emit_rerun_tree(dir: &Path) {
    let Ok(entries) = fs::read_dir(dir) else {
        return;
    };
    let mut paths: Vec<PathBuf> = entries.flatten().map(|e| e.path()).collect();
    paths.sort();
    for p in paths {
        if p.is_dir() {
            emit_rerun_tree(&p);
        } else if let Some(ext) = p.extension().and_then(|e| e.to_str()) {
            if matches!(ext, "cpp" | "c" | "h" | "hpp" | "inl" | "inc" | "cmake") {
                println!("cargo:rerun-if-changed={}", p.display());
            }
        }
    }
}

fn build_tu_args(
    cxx: &str,
    src: &Path,
    obj: &Path,
    inc_dir: &Path,
    src_dir: &Path,
    extra_defs: &[String],
    isa_flags: &[String],
) -> Vec<String> {
    let mut args: Vec<String> = vec![
        cxx.to_string(),
        "-std=c++20".to_string(),
        "-O3".to_string(),
        "-DNDEBUG".to_string(),
        "-fPIC".to_string(),
        "-Wall".to_string(),
        "-Wextra".to_string(),
        "-Wpedantic".to_string(),
        "-Wvla".to_string(),
        "-Werror".to_string(),
        "-fno-exceptions".to_string(),
        "-fno-rtti".to_string(),
        "-fno-lto".to_string(),
        "-fvisibility=hidden".to_string(),
        "-fvisibility-inlines-hidden".to_string(),
        "-fstack-usage".to_string(),
        "-DBOBCAT_BUILDING=1".to_string(),
        "-DBOBCAT_STATIC=1".to_string(),
        "-DBOBCAT_ENABLE_TEST_HOOKS=0".to_string(),
    ];
    for d in extra_defs {
        args.push(format!("-D{d}"));
    }
    for f in isa_flags {
        args.push(f.clone());
    }
    args.push(format!("-I{}", inc_dir.display()));
    args.push(format!("-I{}", src_dir.display()));
    args.push("-c".to_string());
    args.push(src.display().to_string());
    args.push("-o".to_string());
    args.push(obj.display().to_string());
    args
}

fn compile_tu(
    cxx: &str,
    src: &Path,
    obj: &Path,
    inc_dir: &Path,
    src_dir: &Path,
    extra_defs: &[String],
    isa_flags: &[String],
) {
    let args = build_tu_args(cxx, src, obj, inc_dir, src_dir, extra_defs, isa_flags);
    let status = Command::new(&args[0])
        .args(&args[1..])
        .status()
        .unwrap_or_else(|e| panic!("failed to spawn {cxx} for {}: {e}", src.display()));
    if !status.success() {
        panic!("C++ compilation failed for {}", src.display());
    }
}

fn json_escape(s: &str) -> String {
    let mut out = String::with_capacity(s.len() + 2);
    out.push('"');
    for ch in s.chars() {
        match ch {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c => out.push(c),
        }
    }
    out.push('"');
    out
}
fn write_compile_commands(
    out_dir: &Path,
    cxx: &str,
    inc_dir: &Path,
    src_dir: &Path,
    jobs: &[CompileJob],
) {
    let mut json = String::from("[\n");
    for (idx, j) in jobs.iter().enumerate() {
        let args = build_tu_args(cxx, &j.src, &j.obj, inc_dir, src_dir, &j.defs, &j.flags);
        json.push_str("  {\n");
        json.push_str(&format!(
            "    \"directory\": {},\n",
            json_escape(&out_dir.display().to_string())
        ));
        json.push_str(&format!(
            "    \"file\": {},\n",
            json_escape(&j.src.display().to_string())
        ));
        json.push_str(&format!(
            "    \"output\": {},\n",
            json_escape(&j.obj.display().to_string())
        ));
        json.push_str("    \"arguments\": [");
        for (a_i, a) in args.iter().enumerate() {
            if a_i > 0 {
                json.push_str(", ");
            }
            json.push_str(&json_escape(a));
        }
        json.push_str("]\n  }");
        if idx + 1 < jobs.len() {
            json.push(',');
        }
        json.push('\n');
    }
    json.push_str("]\n");
    fs::write(out_dir.join("compile_commands.json"), json).expect("write compile_commands.json");
}
struct CompileJob {
    src: PathBuf,
    obj: PathBuf,
    defs: Vec<String>,
    flags: Vec<String>,
}

fn run_jobs_parallel(cxx: &str, inc_dir: &Path, src_dir: &Path, jobs: &[CompileJob]) {
    let max_threads = env::var("NUM_JOBS")
        .ok()
        .and_then(|s| s.parse::<usize>().ok())
        .unwrap_or(4)
        .clamp(1, 8)
        .min(jobs.len().max(1));

    if max_threads <= 1 {
        for j in jobs {
            compile_tu(cxx, &j.src, &j.obj, inc_dir, src_dir, &j.defs, &j.flags);
        }
        return;
    }

    let next_idx = std::sync::atomic::AtomicUsize::new(0);
    std::thread::scope(|s| {
        for _ in 0..max_threads {
            let next_ref = &next_idx;
            s.spawn(move || loop {
                let idx = next_ref.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
                if idx >= jobs.len() {
                    break;
                }
                let j = &jobs[idx];
                compile_tu(cxx, &j.src, &j.obj, inc_dir, src_dir, &j.defs, &j.flags);
            });
        }
    });
}

fn main() {
    println!("cargo:rerun-if-env-changed=BOBCAT_LIB_DIR");
    println!("cargo:rerun-if-env-changed=CXX");
    println!("cargo:rerun-if-env-changed=AR");

    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let repo_root = manifest_dir
        .join("../../..")
        .canonicalize()
        .expect("locate bobcat repo root");
    let out_dir = PathBuf::from(env::var("OUT_DIR").unwrap());
    let target_arch = env::var("CARGO_CFG_TARGET_ARCH").unwrap();
    let target_os = env::var("CARGO_CFG_TARGET_OS").unwrap();

    // Optional pre-built library override via BOBCAT_LIB_DIR
    if let Ok(lib_dir) = env::var("BOBCAT_LIB_DIR") {
        let lib_dir_path = Path::new(&lib_dir);
        println!("cargo:rustc-link-search=native={lib_dir}");
        if lib_dir_path.join("libbobcat_static.a").is_file() {
            println!("cargo:rustc-link-lib=static=bobcat_static");
        } else if lib_dir_path.join("libbobcat.a").is_file() {
            println!("cargo:rustc-link-lib=static=bobcat");
        } else {
            println!("cargo:rustc-link-lib=dylib=bobcat");
            if target_os == "linux" {
                println!("cargo:rustc-link-arg=-Wl,-rpath,{lib_dir}");
            }
        }
        if target_os == "macos" {
            println!("cargo:rustc-link-lib=c++");
        } else if target_os != "windows" {
            println!("cargo:rustc-link-lib=stdc++");
        }
        return;
    }

    let inc_dir = repo_root.join("include");
    let src_dir = repo_root.join("src");
    println!(
        "cargo:rerun-if-changed={}",
        repo_root.join("CMakeLists.txt").display()
    );
    println!(
        "cargo:rerun-if-changed={}",
        repo_root.join("cmake/BobcatISA.cmake").display()
    );
    emit_rerun_tree(&inc_dir);
    emit_rerun_tree(&src_dir);

    let cxx = env::var("CXX").unwrap_or_else(|_| "c++".to_string());
    let ar = env::var("AR").unwrap_or_else(|_| "ar".to_string());

    let obj_dir = out_dir.join("bobcat_objs");
    let _ = fs::remove_dir_all(&obj_dir);
    fs::create_dir_all(&obj_dir).expect("create bobcat_objs dir");

    let mut baseline_flags: Vec<String> = match target_arch.as_str() {
        "x86_64" => x86_baseline_flags(),
        "aarch64" => ARM64_BASELINE_FLAGS.iter().map(|s| (*s).to_string()).collect(),
        _ => Vec::new(),
    };

    // 1. Collect all core/baseline TUs matching CMakeLists.txt
    let mut core_sources: Vec<String> = vec![
        "src/core/api.cpp".to_string(),
        "src/core/dispatch.cpp".to_string(),
        "src/core/commit.cpp".to_string(),
        "src/verify/api.cpp".to_string(),
        "src/verify/posterior.cpp".to_string(),
        "src/verify/calibration.cpp".to_string(),
        "src/kernels/bobcat_kernels_scalar.cpp".to_string(),
    ];

    const MODULE_ENTRIES: &[&str] = &[
        "rs1b",
        "qr_header",
        "golay_short",
        "viterbi_wava",
        "mlse",
        "osd",
        "ldpc_hf",
        "vara_hf",
        "adsb",
        "ble",
        "rfid",
    ];
    for m in MODULE_ENTRIES {
        let live_api = format!("src/{m}/api.cpp");
        if repo_root.join(&live_api).is_file() {
            core_sources.push(live_api);
        } else {
            core_sources.push(format!("src/core/deferred/{m}.cpp"));
        }
    }

    // Auto-discover module sources.cmake and simd.cmake (picks up M1/M2 and future M3 modules!)
    let mut simd_tus = root_simd_tus(&target_arch);
    let mut subdirs: Vec<PathBuf> = fs::read_dir(&src_dir)
        .expect("read src/")
        .flatten()
        .map(|e| e.path())
        .filter(|p| p.is_dir())
        .collect();
    subdirs.sort();

    for sub in &subdirs {
        let sources_cmake = sub.join("sources.cmake");
        if sources_cmake.is_file() {
            parse_sources_cmake(&sources_cmake, &mut core_sources);
        }
        let simd_cmake = sub.join("simd.cmake");
        if simd_cmake.is_file() {
            parse_simd_cmake(&simd_cmake, &target_arch, &mut simd_tus);
        }
    }

    // Deduplicate while preserving deterministic order
    let mut seen_core = BTreeSet::new();
    core_sources.retain(|p| seen_core.insert(p.clone()));
    let mut seen_simd = BTreeSet::new();
    simd_tus.retain(|t| seen_simd.insert(t.rel_path.clone()));

    // Match BobcatISA.cmake: Darwin's default CPU can enable post-v8.0
    // instructions even when -march is specified.
    if target_arch == "aarch64" && target_os == "macos" {
        baseline_flags.insert(0, "-mcpu=generic".to_string());
        for tu in &mut simd_tus {
            tu.flags.insert(0, "-mcpu=generic".to_string());
        }
    }

    let mut dispatch_defs: Vec<String> = Vec::new();
    let mut jobs: Vec<CompileJob> = Vec::new();
    let mut objs: Vec<PathBuf> = Vec::new();

    for tu in &simd_tus {
        let src = repo_root.join(&tu.rel_path);
        if src.is_file() {
            let obj_name = tu.rel_path.replace('/', "_").replace(".cpp", ".o");
            let obj = obj_dir.join(obj_name);
            dispatch_defs.push(tu.define.clone());
            objs.push(obj.clone());
            jobs.push(CompileJob {
                src,
                obj,
                defs: Vec::new(),
                flags: tu.flags.clone(),
            });
        }
    }

    for rel in &core_sources {
        let src = repo_root.join(rel);
        if src.is_file() {
            let obj_name = rel.replace('/', "_").replace(".cpp", ".o");
            let obj = obj_dir.join(obj_name);
            objs.push(obj.clone());
            jobs.push(CompileJob {
                src,
                obj,
                defs: dispatch_defs.clone(),
                flags: baseline_flags.clone(),
            });
        }
    }

    write_compile_commands(&out_dir, &cxx, &inc_dir, &src_dir, &jobs);
    run_jobs_parallel(&cxx, &inc_dir, &src_dir, &jobs);

    let archive = out_dir.join("libbobcat.a");
    let _ = fs::remove_file(&archive);
    let mut ar_cmd = Command::new(&ar);
    ar_cmd.arg("crus").arg(&archive);
    for obj in &objs {
        ar_cmd.arg(obj);
    }
    let ar_status = ar_cmd
        .status()
        .unwrap_or_else(|e| panic!("failed to spawn {ar}: {e}"));
    if !ar_status.success() {
        panic!("{ar} failed creating {}", archive.display());
    }

    println!("cargo:rustc-link-search=native={}", out_dir.display());
    println!("cargo:rustc-link-lib=static=bobcat");
    if target_os == "macos" {
        println!("cargo:rustc-link-lib=c++");
    } else if target_os != "windows" {
        println!("cargo:rustc-link-lib=stdc++");
    }
}
