use std::collections::{BTreeMap, BTreeSet};
use std::env;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

const FALLBACK_COMMON_CXX_FLAGS: &[&str] = &[
    "-Wall",
    "-Wextra",
    "-Wpedantic",
    "-Wvla",
    "-fno-exceptions",
    "-fno-rtti",
    "-fno-lto",
    "-fvisibility=hidden",
    "-fvisibility-inlines-hidden",
];

const FALLBACK_X86_TAIL_DISABLES: &[&str] = &[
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

const FALLBACK_X86_BASELINE_PREFIX: &[&str] = &[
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

const FALLBACK_ARM64_BASELINE_FLAGS: &[&str] = &[
    "-march=armv8-a+nosimd+nocrypto",
    "-mgeneral-regs-only",
    "-mno-outline-atomics",
];

const FALLBACK_WASM32_BASELINE_FLAGS: &[&str] = &[
    "-mno-simd128",
    "-mno-relaxed-simd",
];

struct SimdTu {
    rel_path: String,
    src_override: Option<PathBuf>,
    priv_inc_dir: PathBuf,
    define: String,
    flags: Vec<String>,
}

struct IsaConfig {
    common_flags: Vec<String>,
    baseline_flags: Vec<String>,
    vars: BTreeMap<String, Vec<String>>,
}

fn strip_cmake_line_comment(line: &str) -> &str {
    match line.find('#') {
        Some(idx) => &line[..idx],
        None => line,
    }
}

fn detect_is_clang(cxx: &str, target_os: &str) -> bool {
    if let Ok(out) = Command::new(cxx).arg("--version").output() {
        let ver = String::from_utf8_lossy(&out.stdout).to_ascii_lowercase();
        if ver.contains("clang") {
            return true;
        }
        if ver.contains("g++") || ver.contains("gcc") || ver.contains("free software foundation") {
            return false;
        }
    }
    cxx.to_ascii_lowercase().contains("clang") || target_os == "macos"
}

fn eval_cmake_if_cond(
    cond: &str,
    target_arch: &str,
    target_os: &str,
    is_clang: bool,
    has_wasm_simd128: bool,
) -> bool {
    let trimmed = cond.trim();
    if trimmed == "BOBCAT_BUILD_SOFT_DECISION" {
        return true;
    }
    if trimmed == "BOBCAT_IS_X86_64" {
        return target_arch == "x86_64";
    }
    if trimmed == "BOBCAT_IS_ARM64" {
        return target_arch == "aarch64";
    }
    if trimmed == "BOBCAT_IS_WASM32" {
        return target_arch == "wasm32";
    }
    if trimmed == "BOBCAT_USE_WASM_SIMD128"
        || (trimmed.contains("BOBCAT_IS_WASM32") && trimmed.contains("BOBCAT_USE_WASM_SIMD128"))
    {
        return target_arch == "wasm32" && has_wasm_simd128;
    }
    if trimmed == "BOBCAT_WASM_RELAXED_SIMD" {
        return false;
    }
    if trimmed == "BOBCAT_IS_CLANG_CL" || trimmed.contains("CMAKE_CXX_SIMULATE_ID") {
        return false;
    }
    if trimmed == "MSVC" {
        return false;
    }
    if trimmed.contains("BOBCAT_WARNINGS_AS_ERRORS") || trimmed.contains("BOBCAT_TEST_HOOKS") {
        return false;
    }
    if trimmed.contains("CMAKE_SYSTEM_PROCESSOR") || trimmed.contains("BOBCAT_PROC_LOWER") {
        let lower = trimmed.to_ascii_lowercase();
        return if lower.contains("x86_64") || lower.contains("amd64") {
            target_arch == "x86_64"
        } else if lower.contains("aarch64") || lower.contains("arm64") {
            target_arch == "aarch64"
        } else if lower.contains("wasm") {
            target_arch == "wasm32"
        } else {
            false
        };
    }
    if trimmed.contains("APPLE") {
        let os_ok = matches!(target_os, "macos" | "ios" | "tvos" | "watchos" | "visionos");
        if trimmed == "NOT APPLE" {
            return !os_ok;
        }
        let compiler_ok = !trimmed.contains("Clang") || is_clang;
        return os_ok && compiler_ok;
    }
    if trimmed.contains("CMAKE_CXX_COMPILER_ID") && trimmed.contains("GNU|Clang") {
        return true;
    }
    false
}

fn expand_cmake_tokens(raw_tokens: &[&str], vars: &BTreeMap<String, Vec<String>>) -> Vec<String> {
    let mut out = Vec::new();
    for tok in raw_tokens {
        let t = tok.trim_matches('"');
        if let Some(var_name) = t.strip_prefix("${").and_then(|s| s.strip_suffix('}')) {
            if let Some(vals) = vars.get(var_name) {
                out.extend(vals.iter().cloned());
            }
        } else if !t.is_empty() {
            out.push(t.to_string());
        }
    }
    out
}

struct CmakeStmt {
    cmd: String,
    args: String,
}

/// Tokenizes top-level `cmd(args)` statements while tracking nested parentheses.
fn parse_cmake_statements(text: &str) -> Vec<CmakeStmt> {
    let mut cleaned = String::with_capacity(text.len());
    for line in text.lines() {
        cleaned.push_str(strip_cmake_line_comment(line));
        cleaned.push('\n');
    }

    let mut stmts = Vec::new();
    let bytes = cleaned.as_bytes();
    let mut i = 0usize;
    while i < bytes.len() {
        while i < bytes.len() && bytes[i].is_ascii_whitespace() {
            i += 1;
        }
        if i >= bytes.len() {
            break;
        }
        let cmd_start = i;
        while i < bytes.len() && !bytes[i].is_ascii_whitespace() && bytes[i] != b'(' {
            i += 1;
        }
        let cmd = cleaned[cmd_start..i].to_ascii_lowercase();
        while i < bytes.len() && bytes[i].is_ascii_whitespace() {
            i += 1;
        }
        if i >= bytes.len() || bytes[i] != b'(' {
            while i < bytes.len() && bytes[i] != b'\n' {
                i += 1;
            }
            continue;
        }
        i += 1; // consume '('
        let args_start = i;
        let mut depth = 1usize;
        let mut in_quotes = false;
        while i < bytes.len() && depth > 0 {
            let b = bytes[i];
            if b == b'"' {
                in_quotes = !in_quotes;
            } else if !in_quotes {
                if b == b'(' {
                    depth += 1;
                } else if b == b')' {
                    depth -= 1;
                    if depth == 0 {
                        break;
                    }
                }
            }
            i += 1;
        }
        let args = cleaned[args_start..i].to_string();
        if i < bytes.len() && bytes[i] == b')' {
            i += 1;
        }
        if !cmd.is_empty() {
            stmts.push(CmakeStmt { cmd, args });
        }
    }
    stmts
}

fn parse_bobcat_isa_cmake(
    path: &Path,
    target_arch: &str,
    target_os: &str,
    is_clang: bool,
    has_wasm_simd128: bool,
) -> IsaConfig {
    let mut vars: BTreeMap<String, Vec<String>> = BTreeMap::new();
    vars.insert(
        "BOBCAT_X86_TAIL_DISABLES".to_string(),
        FALLBACK_X86_TAIL_DISABLES
            .iter()
            .map(|s| (*s).to_string())
            .collect(),
    );
    let mut common_flags = Vec::new();
    let mut baseline_flags = Vec::new();

    if path.is_file() {
        let text = fs::read_to_string(path)
            .unwrap_or_else(|e| panic!("failed to read {}: {e}", path.display()));
        let mut cond_stack: Vec<(bool, bool, bool)> = Vec::new();
        let is_active = |st: &[(bool, bool, bool)]| match st.last() {
            Some(x) => x.2,
            None => true,
        };

        for stmt in parse_cmake_statements(&text) {
            match stmt.cmd.as_str() {
                "if" => {
                    let parent = is_active(&cond_stack);
                    let c = eval_cmake_if_cond(&stmt.args, target_arch, target_os, is_clang, has_wasm_simd128);
                    cond_stack.push((parent, c, parent && c));
                }
                "elseif" => {
                    if let Some((parent, taken, _)) = cond_stack.pop() {
                        if taken {
                            cond_stack.push((parent, true, false));
                        } else {
                            let c = eval_cmake_if_cond(&stmt.args, target_arch, target_os, is_clang, has_wasm_simd128);
                            cond_stack.push((parent, c, parent && c));
                        }
                    }
                }
                "else" => {
                    if let Some((parent, taken, _)) = cond_stack.pop() {
                        cond_stack.push((parent, true, parent && !taken));
                    }
                }
                "endif" => {
                    let _ = cond_stack.pop();
                }
                "set" if is_active(&cond_stack) => {
                    let toks: Vec<&str> = stmt.args.split_whitespace().collect();
                    if let Some((&var_name, rest)) = toks.split_first() {
                        let expanded = expand_cmake_tokens(rest, &vars);
                        vars.insert(var_name.to_string(), expanded);
                    }
                }
                "list" if is_active(&cond_stack) => {
                    let toks: Vec<&str> = stmt.args.split_whitespace().collect();
                    if toks.len() >= 3 && toks[0] == "APPEND" {
                        let expanded = expand_cmake_tokens(&toks[2..], &vars);
                        if toks[1] == "BOBCAT_COMMON_CXX_FLAGS" {
                            for f in expanded {
                                if f != "-Werror" && f != "-fstack-usage" {
                                    common_flags.push(f);
                                }
                            }
                        } else if toks[1] == "BOBCAT_BASELINE_ISA_FLAGS" {
                            baseline_flags.extend(expanded);
                        }
                    }
                }
                _ => {}
            }
        }
    }

    if common_flags.is_empty() {
        common_flags = FALLBACK_COMMON_CXX_FLAGS
            .iter()
            .map(|s| (*s).to_string())
            .collect();
    }
    if baseline_flags.is_empty() {
        baseline_flags = match target_arch {
            "x86_64" => FALLBACK_X86_BASELINE_PREFIX
                .iter()
                .chain(FALLBACK_X86_TAIL_DISABLES.iter())
                .map(|s| (*s).to_string())
                .collect(),
            "aarch64" => FALLBACK_ARM64_BASELINE_FLAGS
                .iter()
                .map(|s| (*s).to_string())
                .collect(),
            "wasm32" => FALLBACK_WASM32_BASELINE_FLAGS
                .iter()
                .map(|s| (*s).to_string())
                .collect(),
            _ => Vec::new(),
        };
    }

    IsaConfig {
        common_flags,
        baseline_flags,
        vars,
    }
}

/// Parses `set(<var_name> ...)` and `list(APPEND <var_name> ...)` entries.
fn parse_sources_cmake_var(path: &Path, var_name: &str, out: &mut Vec<String>) {
    let text = fs::read_to_string(path)
        .unwrap_or_else(|e| panic!("failed to read {}: {e}", path.display()));
    for stmt in parse_cmake_statements(&text) {
        let toks: Vec<&str> = stmt.args.split_whitespace().collect();
        if stmt.cmd == "set" && toks.len() >= 2 && toks[0] == var_name {
            for tok in &toks[1..] {
                let unq = tok.trim_matches('"');
                if (unq.ends_with(".cpp") || unq.ends_with(".c")) && !unq.contains("${") {
                    out.push(unq.to_string());
                }
            }
        } else if stmt.cmd == "list"
            && toks.len() >= 3
            && toks[0] == "APPEND"
            && toks[1] == var_name
        {
            for tok in &toks[2..] {
                let unq = tok.trim_matches('"');
                if (unq.ends_with(".cpp") || unq.ends_with(".c")) && !unq.contains("${") {
                    out.push(unq.to_string());
                }
            }
        }
    }
}

/// Parses `foreach(_mod IN ITEMS ...)` module dispatch list from root `CMakeLists.txt`.
fn parse_root_modules(path: &Path) -> Vec<String> {
    let mut mods = Vec::new();
    if let Ok(text) = fs::read_to_string(path) {
        for stmt in parse_cmake_statements(&text) {
            if stmt.cmd == "foreach" {
                let toks: Vec<&str> = stmt.args.split_whitespace().collect();
                if toks.len() >= 4 && toks[0] == "_mod" && toks[1] == "IN" && toks[2] == "ITEMS" {
                    for m in &toks[3..] {
                        let clean = m.trim_matches('"');
                        if !clean.is_empty() {
                            mods.push(clean.to_string());
                        }
                    }
                }
            }
        }
    }
    if mods.is_empty() {
        for m in [
            "rs1b",
            "golay_short",
            "viterbi_wava",
            "mlse",
            "osd",
            "ldpc_hf",
            "vara_hf",
            "adsb",
            "ble",
            "rfid",
            "tpc",
            "qr_model2",
        ] {
            mods.push(m.to_string());
        }
    }
    mods
}

/// Parses `<simd_cmd>(...)` / `<wasm_cmd>(...)` calls inside arch-guarded blocks from `CMakeLists.txt` or `simd.cmake`.
#[allow(clippy::too_many_arguments)]
fn parse_simd_cmake(
    path: &Path,
    simd_cmd: &str,
    wasm_cmd: &str,
    priv_inc_dir: &Path,
    repo_root: &Path,
    wasm_gen_dir: &Path,
    target_arch: &str,
    target_os: &str,
    is_clang: bool,
    has_wasm_simd128: bool,
    vars: &BTreeMap<String, Vec<String>>,
    out: &mut Vec<SimdTu>,
) {
    let text = fs::read_to_string(path)
        .unwrap_or_else(|e| panic!("failed to read {}: {e}", path.display()));
    let mut cond_stack: Vec<(bool, bool, bool)> = Vec::new();
    let is_active = |st: &[(bool, bool, bool)]| match st.last() {
        Some(x) => x.2,
        None => true,
    };

    for stmt in parse_cmake_statements(&text) {
        match stmt.cmd.as_str() {
            "if" => {
                let parent = is_active(&cond_stack);
                let c = eval_cmake_if_cond(&stmt.args, target_arch, target_os, is_clang, has_wasm_simd128);
                cond_stack.push((parent, c, parent && c));
            }
            "elseif" => {
                if let Some((parent, taken, _)) = cond_stack.pop() {
                    if taken {
                        cond_stack.push((parent, true, false));
                    } else {
                        let c = eval_cmake_if_cond(&stmt.args, target_arch, target_os, is_clang, has_wasm_simd128);
                        cond_stack.push((parent, c, parent && c));
                    }
                }
            }
            "else" => {
                if let Some((parent, taken, _)) = cond_stack.pop() {
                    cond_stack.push((parent, true, parent && !taken));
                }
            }
            "endif" => {
                let _ = cond_stack.pop();
            }
            cmd if cmd == simd_cmd && is_active(&cond_stack) => {
                let tokens: Vec<&str> = stmt.args.split_whitespace().collect();
                if tokens.len() >= 4 {
                    let rel_path = tokens[1].trim_matches('"').to_string();
                    let def_name = tokens[2].trim_matches('"');
                    let define = if def_name.contains('=') {
                        def_name.to_string()
                    } else {
                        format!("{def_name}=1")
                    };
                    let flags = expand_cmake_tokens(&tokens[3..], vars)
                        .into_iter()
                        .filter_map(|flag| {
                            // Evaluate the per-compiler switches used in src/fec/simd.cmake.
                            if let Some(expr) = flag.strip_prefix("$<$<CXX_COMPILER_ID:") {
                                let (id, arg) = expr.strip_suffix('>')?.split_once(">:")?;
                                return match id {
                                    "GNU" if !is_clang => Some(arg.to_owned()),
                                    "Clang" if is_clang => Some(arg.to_owned()),
                                    _ => None,
                                };
                            }
                            Some(flag)
                        })
                        .collect();
                    out.push(SimdTu {
                        rel_path,
                        src_override: None,
                        priv_inc_dir: priv_inc_dir.to_path_buf(),
                        define,
                        flags,
                    });
                }
            }
            cmd if cmd == wasm_cmd && is_active(&cond_stack) => {
                let tokens: Vec<&str> = stmt.args.split_whitespace().collect();
                if tokens.len() >= 3 {
                    let stem = tokens[1].trim_matches('"');
                    let def_name = tokens[2].trim_matches('"');
                    let define = if def_name.contains('=') {
                        def_name.to_string()
                    } else {
                        format!("{def_name}=1")
                    };
                    let inl_src = repo_root.join(format!("{stem}.inl"));
                    let gen_cpp = wasm_gen_dir.join(format!("{stem}.cpp"));
                    if let Some(parent) = gen_cpp.parent() {
                        fs::create_dir_all(parent).expect("create wasm_gen subdir");
                    }
                    fs::copy(&inl_src, &gen_cpp).unwrap_or_else(|e| {
                        panic!("failed to stage {} -> {}: {e}", inl_src.display(), gen_cpp.display())
                    });
                    let flags = vars
                        .get("BOBCAT_WASM_SIMD_FLAGS")
                        .cloned()
                        .unwrap_or_else(|| {
                            vec!["-msimd128".to_string(), "-mno-relaxed-simd".to_string()]
                        });
                    out.push(SimdTu {
                        rel_path: format!("{stem}.cpp"),
                        src_override: Some(gen_cpp),
                        priv_inc_dir: priv_inc_dir.to_path_buf(),
                        define,
                        flags,
                    });
                }
            }
            _ => {}
        }
    }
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

#[allow(clippy::too_many_arguments)]
fn build_tu_args(
    cxx: &str,
    cxx_extra_args: &[String],
    target_arch: &str,
    common_flags: &[String],
    enable_werror: bool,
    enable_stack_usage: bool,
    src: &Path,
    obj: &Path,
    inc_dir: &Path,
    src_dir: &Path,
    extra_defs: &[String],
    isa_flags: &[String],
) -> Vec<String> {
    let mut args: Vec<String> = Vec::with_capacity(32);
    args.push(cxx.to_string());
    args.extend(cxx_extra_args.iter().cloned());
    args.push("-std=c++20".to_string());
    args.push("-O3".to_string());
    args.push("-DNDEBUG".to_string());
    if target_arch != "wasm32" {
        args.push("-fPIC".to_string());
    }
    args.extend(common_flags.iter().cloned());
    if enable_werror {
        args.push("-Werror".to_string());
    }
    if enable_stack_usage {
        args.push("-fstack-usage".to_string());
    }
    args.push("-DBOBCAT_BUILDING=1".to_string());
    args.push("-DBOBCAT_STATIC=1".to_string());
    args.push("-DBOBCAT_ENABLE_TEST_HOOKS=0".to_string());
    if !isa_flags.is_empty() {
        args.push("-DBOBCAT_HAS_TU_TARGET_FLAGS=1".to_string());
    }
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

#[allow(clippy::too_many_arguments)]
fn compile_tu(
    cxx: &str,
    cxx_extra_args: &[String],
    target_arch: &str,
    common_flags: &[String],
    enable_werror: bool,
    enable_stack_usage: bool,
    src: &Path,
    obj: &Path,
    inc_dir: &Path,
    src_dir: &Path,
    extra_defs: &[String],
    isa_flags: &[String],
) {
    let args = build_tu_args(
        cxx,
        cxx_extra_args,
        target_arch,
        common_flags,
        enable_werror,
        enable_stack_usage,
        src,
        obj,
        inc_dir,
        src_dir,
        extra_defs,
        isa_flags,
    );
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

struct CompileJob {
    src: PathBuf,
    obj: PathBuf,
    priv_inc_dir: PathBuf,
    defs: Vec<String>,
    flags: Vec<String>,
}

#[allow(clippy::too_many_arguments)]
fn write_compile_commands(
    out_dir: &Path,
    cxx: &str,
    cxx_extra_args: &[String],
    target_arch: &str,
    common_flags: &[String],
    enable_werror: bool,
    enable_stack_usage: bool,
    inc_dir: &Path,
    jobs: &[CompileJob],
) {
    let mut json = String::from("[\n");
    for (idx, j) in jobs.iter().enumerate() {
        let args = build_tu_args(
            cxx,
            cxx_extra_args,
            target_arch,
            common_flags,
            enable_werror,
            enable_stack_usage,
            &j.src,
            &j.obj,
            inc_dir,
            &j.priv_inc_dir,
            &j.defs,
            &j.flags,
        );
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

#[allow(clippy::too_many_arguments)]
fn run_jobs_parallel(
    cxx: &str,
    cxx_extra_args: &[String],
    target_arch: &str,
    common_flags: &[String],
    enable_werror: bool,
    enable_stack_usage: bool,
    inc_dir: &Path,
    jobs: &[CompileJob],
) {
    let max_threads = env::var("NUM_JOBS")
        .ok()
        .and_then(|s| s.parse::<usize>().ok())
        .filter(|&n| n > 0)
        .unwrap_or_else(|| {
            std::thread::available_parallelism()
                .map(|n| n.get())
                .unwrap_or(4)
        })
        .min(jobs.len().max(1));

    let next_idx = std::sync::atomic::AtomicUsize::new(0);
    std::thread::scope(|s| {
        for _ in 0..max_threads {
            s.spawn(|| loop {
                let idx = next_idx.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
                if idx >= jobs.len() {
                    break;
                }
                let j = &jobs[idx];
                compile_tu(
                    cxx,
                    cxx_extra_args,
                    target_arch,
                    common_flags,
                    enable_werror,
                    enable_stack_usage,
                    &j.src,
                    &j.obj,
                    inc_dir,
                    &j.priv_inc_dir,
                    &j.defs,
                    &j.flags,
                );
            });
        }
    });
}

fn resolve_prebuilt_artifact(
    lib_dir: &str,
    stem: &str,
    force_static: bool,
    target_os: &str,
    target_env: &str,
) -> PathBuf {
    let dir = Path::new(lib_dir);
    let cands: Vec<String> = if force_static {
        if target_env == "msvc" {
            vec![format!("{stem}_static.lib")]
        } else {
            vec![format!("lib{stem}_static.a"), format!("lib{stem}.a")]
        }
    } else if target_env == "msvc" {
        vec![format!("{stem}.lib")]
    } else if matches!(target_os, "macos" | "ios" | "tvos" | "watchos" | "visionos") {
        vec![format!("lib{stem}.dylib")]
    } else if target_os == "windows" {
        vec![
            format!("lib{stem}.dll.a"),
            format!("{stem}.dll.a"),
            format!("{stem}.dll"),
        ]
    } else {
        vec![format!("lib{stem}.so")]
    };
    for name in &cands {
        let p = dir.join(name);
        if p.is_file() {
            return p;
        }
    }
    panic!(
        "BOBCAT_LIB_DIR={lib_dir} does not contain the expected prebuilt Bobcat library artifact \
         (expected one of {cands:?} for force_static={force_static}, target_os={target_os}, target_env={target_env})"
    );
}

fn split_command_tokens(raw: &str, windows_mode: bool) -> Vec<String> {
    let mut out = Vec::new();
    let mut cur = String::new();
    let mut in_token = false;
    let mut quote: Option<char> = None;
    let mut chars = raw.chars().peekable();
    while let Some(ch) = chars.next() {
        match quote {
            Some(q) => {
                if ch == q {
                    quote = None;
                } else if ch == '\\'
                    && q == '"'
                    && ((!windows_mode) || matches!(chars.peek(), Some('"')))
                {
                    if let Some(nxt) = chars.next() {
                        cur.push(nxt);
                    } else {
                        cur.push(ch);
                    }
                } else {
                    cur.push(ch);
                }
            }
            None => {
                if ch.is_whitespace() {
                    if in_token {
                        out.push(std::mem::take(&mut cur));
                        in_token = false;
                    }
                } else if ch == '"' || (!windows_mode && ch == '\'') {
                    quote = Some(ch);
                    in_token = true;
                } else if ch == '\\' && !windows_mode {
                    in_token = true;
                    if let Some(nxt) = chars.next() {
                        cur.push(nxt);
                    } else {
                        cur.push(ch);
                    }
                } else {
                    in_token = true;
                    cur.push(ch);
                }
            }
        }
    }
    if in_token {
        out.push(cur);
    }
    out
}

fn strip_trailing_version(s: &str) -> &str {
    if let Some(idx) = s.rfind('-') {
        let tail = &s[idx + 1..];
        if !tail.is_empty()
            && tail.bytes().all(|b| b.is_ascii_digit() || b == b'.')
            && tail.bytes().any(|b| b.is_ascii_digit())
        {
            return &s[..idx];
        }
    }
    s
}

fn is_bare_or_prefixed_raw_linker(cmd: &str) -> bool {
    let base = Path::new(cmd)
        .file_name()
        .and_then(|s| s.to_str())
        .unwrap_or(cmd)
        .to_ascii_lowercase();
    let no_exe = base.strip_suffix(".exe").unwrap_or(&base);
    let stripped = strip_trailing_version(no_exe);
    const RAW_LINKERS: &[&str] = &[
        "ld", "ld.bfd", "ld.gold", "ld.lld", "lld", "lld-link", "link", "mold", "ld64.lld",
    ];
    if RAW_LINKERS.contains(&stripped) {
        return true;
    }
    RAW_LINKERS
        .iter()
        .any(|name| stripped.ends_with(&format!("-{name}")))
}

fn is_unsafe_probe_flag(tok: &str) -> bool {
    let low = tok.to_ascii_lowercase();
    matches!(
        low.as_str(),
        "-c" | "/c" | "-s" | "-e" | "/e" | "-fsyntax-only" | "-shared" | "-dylib" | "/dll" | "/ld" | "/ldd"
    ) || low.contains("unresolved-symbols=ignore")
        || low.contains("undefined=dynamic_lookup")
        || low == "-undefined"
        || low == "dynamic_lookup"
}

fn parse_compiler_driver(raw: &str, windows_mode: bool) -> Option<(String, Vec<String>)> {
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return None;
    }
    if Path::new(trimmed).exists() {
        if is_bare_or_prefixed_raw_linker(trimmed) {
            return None;
        }
        return Some((trimmed.to_string(), Vec::new()));
    }
    let toks = split_command_tokens(trimmed, windows_mode);
    if toks.is_empty() {
        return None;
    }
    let mut idx = 0usize;
    while idx < toks.len() {
        let b = Path::new(&toks[idx])
            .file_name()
            .and_then(|s| s.to_str())
            .unwrap_or(&toks[idx])
            .to_ascii_lowercase();
        let stem = b.strip_suffix(".exe").unwrap_or(&b);
        if matches!(stem, "ccache" | "sccache" | "distcc" | "icecc" | "buildcache" | "clcache") {
            idx += 1;
            continue;
        }
        break;
    }
    if idx >= toks.len() {
        return None;
    }
    let bin = toks[idx].clone();
    if is_bare_or_prefixed_raw_linker(&bin) {
        return None;
    }
    // Keep only safe target/sysroot driver arguments from compiler strings; never allow
    // compile-only, shared-library, or undefined-symbol-ignoring flags to weaken the ABI link probe.
    let mut safe_args = Vec::new();
    let mut i = idx + 1;
    while i < toks.len() {
        let t = &toks[i];
        if is_unsafe_probe_flag(t) {
            i += 1;
            continue;
        }
        if matches!(t.as_str(), "-target" | "--target" | "--sysroot" | "-isysroot" | "-B") {
            if i + 1 < toks.len() {
                safe_args.push(t.clone());
                safe_args.push(toks[i + 1].clone());
                i += 2;
                continue;
            }
        } else if t.starts_with("--target=")
            || t.starts_with("--sysroot=")
            || t == "-m32"
            || t == "-m64"
            || t.starts_with("--gcc-toolchain=")
        {
            safe_args.push(t.clone());
        } else if t == "-arch" && i + 1 < toks.len() {
            safe_args.push(t.clone());
            safe_args.push(toks[i + 1].clone());
            i += 2;
            continue;
        }
        i += 1;
    }
    Some((bin, safe_args))
}

fn select_probe_compiler(
    target: &str,
    host: &str,
    target_arch: &str,
    target_os: &str,
    target_env: &str,
    target_abi: &str,
) -> (String, Vec<String>) {
    let target_under = target.replace('-', "_");
    let target_upper = target_under.to_ascii_uppercase();
    let cc_under_key = format!("CC_{target_under}");
    let cc_dash_key = format!("CC_{target}");
    let linker_key = format!("CARGO_TARGET_{target_upper}_LINKER");
    let windows_mode = cfg!(windows);

    println!("cargo:rerun-if-env-changed=CC");
    println!("cargo:rerun-if-env-changed=TARGET_CC");
    println!("cargo:rerun-if-env-changed={cc_under_key}");
    println!("cargo:rerun-if-env-changed={cc_dash_key}");
    println!("cargo:rerun-if-env-changed={linker_key}");
    println!("cargo:rerun-if-env-changed=RUSTC_LINKER");

    let mut chosen: Option<(String, Vec<String>)> = None;
    for key in [&cc_under_key, &cc_dash_key, "TARGET_CC"] {
        if let Ok(v) = env::var(key) {
            if let Some(pair) = parse_compiler_driver(&v, windows_mode) {
                chosen = Some(pair);
                break;
            }
        }
    }
    if chosen.is_none() {
        for key in [&linker_key, "RUSTC_LINKER"] {
            if let Ok(v) = env::var(key) {
                if let Some(pair) = parse_compiler_driver(&v, windows_mode) {
                    chosen = Some(pair);
                    break;
                }
            }
        }
    }
    if chosen.is_none() && target == host {
        if let Ok(v) = env::var("CC") {
            chosen = parse_compiler_driver(&v, windows_mode);
        }
    }

    let (cc_bin, mut args) = chosen.unwrap_or_else(|| {
        if target_env == "msvc" {
            ("clang-cl".to_string(), Vec::new())
        } else if target != host && target_os == "linux" {
            let mut cands: Vec<String> = Vec::new();
            cands.push(format!("{target}-gcc"));
            cands.push(format!("{target}-cc"));
            // Rust splits CARGO_CFG_TARGET_ENV (gnu/musl) from CARGO_CFG_TARGET_ABI (eabihf/eabi);
            // match both (target_arch, target_env, target_abi) and full TARGET triple suffix.
            match (target_arch, target_env, target_abi) {
                ("aarch64", "musl", _) => cands.push("aarch64-linux-musl-gcc".to_string()),
                ("aarch64", "gnu", _) => cands.push("aarch64-linux-gnu-gcc".to_string()),
                ("x86_64", "musl", _) => cands.push("x86_64-linux-musl-gcc".to_string()),
                ("x86_64", "gnu", _) => cands.push("x86_64-linux-gnu-gcc".to_string()),
                ("arm", "musl", "eabihf") => cands.push("arm-linux-musleabihf-gcc".to_string()),
                ("arm", "gnu", "eabihf") => cands.push("arm-linux-gnueabihf-gcc".to_string()),
                ("arm", "musl", "eabi") => cands.push("arm-linux-musleabi-gcc".to_string()),
                ("arm", "gnu", "eabi") => cands.push("arm-linux-gnueabi-gcc".to_string()),
                ("x86", "musl", _) => cands.push("i686-linux-musl-gcc".to_string()),
                ("x86", "gnu", _) => cands.push("i686-linux-gnu-gcc".to_string()),
                _ => {
                    if target_arch == "arm" {
                        if target.ends_with("musleabihf") {
                            cands.push("arm-linux-musleabihf-gcc".to_string());
                        } else if target.ends_with("gnueabihf") {
                            cands.push("arm-linux-gnueabihf-gcc".to_string());
                        } else if target.ends_with("musleabi") {
                            cands.push("arm-linux-musleabi-gcc".to_string());
                        } else if target.ends_with("gnueabi") {
                            cands.push("arm-linux-gnueabi-gcc".to_string());
                        }
                    }
                }
            }
            for cand in cands {
                if Command::new(&cand).arg("--version").output().is_ok() {
                    return (cand, Vec::new());
                }
            }
            if Command::new("clang").arg("--version").output().is_ok() {
                ("clang".to_string(), Vec::new())
            } else if let Ok(v) = env::var("CC") {
                parse_compiler_driver(&v, windows_mode).unwrap_or_else(|| ("cc".to_string(), Vec::new()))
            } else {
                ("cc".to_string(), Vec::new())
            }
        } else if target_os == "macos" {
            ("clang".to_string(), Vec::new())
        } else {
            ("cc".to_string(), Vec::new())
        }
    });

    let base = Path::new(&cc_bin)
        .file_name()
        .and_then(|s| s.to_str())
        .unwrap_or(&cc_bin)
        .to_ascii_lowercase();
    if target != host {
        if base.contains("clang") {
            if !args.iter().any(|a| a.starts_with("--target=") || a == "-target") {
                args.push(format!("--target={target}"));
            }
        } else if target_env != "msvc"
            && target_arch == "x86"
            && host.starts_with("x86_64")
            && !args.iter().any(|a| a == "-m32")
        {
            args.push("-m32".to_string());
        } else if target_env != "msvc"
            && target_arch == "x86_64"
            && host.starts_with("i686")
            && !args.iter().any(|a| a == "-m64")
        {
            args.push("-m64".to_string());
        }
    }

    // Never forward raw CFLAGS / CFLAGS_* into the ABI link probe.
    (cc_bin, args)
}

#[allow(clippy::too_many_arguments)]
fn probe_prebuilt_abi_symbol(
    out_dir: &Path,
    lib_dir: &str,
    artifact_path: &Path,
    force_static: bool,
    target: &str,
    host: &str,
    target_arch: &str,
    target_os: &str,
    target_env: &str,
    target_abi: &str,
) {
    let probe_c = out_dir.join("bobcat_abi_probe.c");
    let probe_obj = out_dir.join("bobcat_abi_probe.obj");
    let probe_neg_obj = out_dir.join("bobcat_abi_probe_neg.obj");
    let (probe_bin, probe_neg_bin) = if target_os == "windows" {
        (out_dir.join("bobcat_abi_probe.exe"), out_dir.join("bobcat_abi_probe_neg.exe"))
    } else {
        (out_dir.join("bobcat_abi_probe"), out_dir.join("bobcat_abi_probe_neg"))
    };
    // Guard with extern "C" when invoked via a C++ driver (e.g. RUSTC_LINKER=g++/clang++).
    let src = r#"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
struct bobcat_plan_info_t;
#ifdef __cplusplus
extern "C"
#else
extern
#endif
int bobcat_plan_info(const void *plan, struct bobcat_plan_info_t *info);
int main(void) {
    return bobcat_plan_info(NULL, NULL) == 0;
}
"#;
    fs::write(&probe_c, src).expect("write bobcat_abi_probe.c");

    let (cc, cc_args) =
        select_probe_compiler(target, host, target_arch, target_os, target_env, target_abi);

    // Negative control: linking the probe WITHOUT the Bobcat archive MUST fail with an
    // unresolved symbol error (guarantees the driver performs a strict executable link rather than
    // silently passing under compile-only/shared/unresolved-symbol modes).
    let _ = fs::remove_file(&probe_neg_bin);
    let _ = fs::remove_file(&probe_neg_obj);
    let mut neg_cmd = Command::new(&cc);
    neg_cmd.args(&cc_args);
    if target_env == "msvc" {
        neg_cmd
            .arg(&probe_c)
            .arg(format!("/Fo{}", probe_neg_obj.display()))
            .arg(format!("/Fe{}", probe_neg_bin.display()));
    } else {
        neg_cmd
            .arg(&probe_c)
            .arg("-o")
            .arg(&probe_neg_bin);
        if target_os == "linux" {
            neg_cmd.arg("-Wl,--no-undefined");
        }
    }
    let neg_out = neg_cmd.output().unwrap_or_else(|e| {
        panic!("failed to invoke C linker `{cc}` for ABI negative-control probe: {e}")
    });
    let _ = fs::remove_file(&probe_neg_bin);
    let _ = fs::remove_file(&probe_neg_obj);
    if neg_out.status.success() {
        panic!(
            "ABI link probe negative control unexpectedly succeeded WITHOUT Bobcat archive using `{cc}` \
             (compiler/linker did not enforce unresolved-symbol rejection for `bobcat_plan_info`)"
        );
    }

    let _ = fs::remove_file(&probe_bin);
    let _ = fs::remove_file(&probe_obj);
    let mut cmd = Command::new(&cc);
    cmd.args(&cc_args);
    if target_env == "msvc" {
        cmd.arg(&probe_c)
            .arg(format!("/Fo{}", probe_obj.display()))
            .arg(format!("/Fe{}", probe_bin.display()))
            .arg("/link")
            .arg(artifact_path);
    } else {
        cmd.arg(&probe_c)
            .arg("-o")
            .arg(&probe_bin)
            .arg(artifact_path);
        if target_os == "linux" {
            cmd.arg("-Wl,--no-undefined");
        }
        if force_static {
            let is_apple = matches!(target_os, "macos" | "ios" | "tvos" | "watchos" | "visionos");
            if is_apple || matches!(target_os, "android" | "freebsd" | "openbsd") {
                cmd.arg("-lc++");
            } else if !matches!(target_os, "windows" | "wasm32" | "wasm64" | "unknown") {
                cmd.arg("-lstdc++").arg("-lm");
            }
        }
    }

    let output = cmd.output().unwrap_or_else(|e| {
        panic!(
            "failed to invoke C linker `{cc}` to probe {} for bobcat_plan_info: {e}",
            artifact_path.display()
        )
    });
    let produced = probe_bin.is_file();
    let _ = fs::remove_file(&probe_bin);
    let _ = fs::remove_file(&probe_obj);
    if !output.status.success() || !produced {
        let stderr = String::from_utf8_lossy(&output.stderr);
        let stdout = String::from_utf8_lossy(&output.stdout);
        panic!(
            "prebuilt artifact {} (BOBCAT_LIB_DIR={lib_dir}) failed ABI link probe for \
             required symbol `bobcat_plan_info` (incompatible library or mismatched \
             static/shared archive; produced={produced}):\nstdout: {stdout}\nstderr: {stderr}",
            artifact_path.display()
        );
    }
}


fn parse_tool_command(raw: &str, windows_mode: bool) -> Option<(String, Vec<String>)> {
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return None;
    }
    if Path::new(trimmed).exists() {
        return Some((trimmed.to_string(), Vec::new()));
    }
    let toks = split_command_tokens(trimmed, windows_mode);
    if toks.is_empty() {
        return None;
    }
    let mut idx = 0usize;
    while idx < toks.len() {
        let b = Path::new(&toks[idx])
            .file_name()
            .and_then(|s| s.to_str())
            .unwrap_or(&toks[idx])
            .to_ascii_lowercase();
        let stem = b.strip_suffix(".exe").unwrap_or(&b);
        if matches!(stem, "ccache" | "sccache" | "distcc" | "icecc" | "buildcache" | "clcache") {
            idx += 1;
            continue;
        }
        break;
    }
    if idx >= toks.len() {
        return None;
    }
    Some((toks[idx].clone(), toks[idx + 1..].to_vec()))
}

fn select_cxx_compiler(
    target: &str,
    host: &str,
    target_arch: &str,
    target_os: &str,
    target_env: &str,
    target_abi: &str,
) -> (String, Vec<String>) {
    let target_under = target.replace('-', "_");
    let cxx_under_key = format!("CXX_{target_under}");
    let cxx_dash_key = format!("CXX_{target}");
    let cxxflags_under_key = format!("CXXFLAGS_{target_under}");
    let cxxflags_dash_key = format!("CXXFLAGS_{target}");
    let windows_mode = cfg!(windows);

    println!("cargo:rerun-if-env-changed={cxx_under_key}");
    println!("cargo:rerun-if-env-changed={cxx_dash_key}");
    println!("cargo:rerun-if-env-changed=TARGET_CXX");
    println!("cargo:rerun-if-env-changed=CXX");
    println!("cargo:rerun-if-env-changed={cxxflags_under_key}");
    println!("cargo:rerun-if-env-changed={cxxflags_dash_key}");
    println!("cargo:rerun-if-env-changed=TARGET_CXXFLAGS");
    println!("cargo:rerun-if-env-changed=WASI_SYSROOT");
    println!("cargo:rerun-if-env-changed=WASI_SDK_PATH");

    let mut chosen: Option<(String, Vec<String>)> = None;
    for key in [&cxx_under_key, &cxx_dash_key, "TARGET_CXX"] {
        if let Ok(v) = env::var(key) {
            if let Some(pair) = parse_tool_command(&v, windows_mode) {
                chosen = Some(pair);
                break;
            }
        }
    }
    if chosen.is_none() && target == host {
        if let Ok(v) = env::var("CXX") {
            chosen = parse_tool_command(&v, windows_mode);
        }
    }

    let (cxx_bin, mut args) = chosen.unwrap_or_else(|| {
        if target_arch == "wasm32" {
            for cand in ["clang++-20", "clang++-19", "clang++-18", "clang++"] {
                if Command::new(cand).arg("--version").output().is_ok() {
                    return (cand.to_string(), Vec::new());
                }
            }
            ("clang++".to_string(), Vec::new())
        } else if target != host && target_os == "linux" {
            let mut cands: Vec<String> = vec![
                format!("{target}-g++"),
                format!("{target}-c++"),
            ];
            match (target_arch, target_env, target_abi) {
                ("aarch64", "musl", _) => cands.push("aarch64-linux-musl-g++".to_string()),
                ("aarch64", "gnu", _) => cands.push("aarch64-linux-gnu-g++".to_string()),
                ("x86_64", "musl", _) => cands.push("x86_64-linux-musl-g++".to_string()),
                ("x86_64", "gnu", _) => cands.push("x86_64-linux-gnu-g++".to_string()),
                ("arm", "musl", "eabihf") => cands.push("arm-linux-musleabihf-g++".to_string()),
                ("arm", "gnu", "eabihf") => cands.push("arm-linux-gnueabihf-g++".to_string()),
                ("arm", "musl", "eabi") => cands.push("arm-linux-musleabi-g++".to_string()),
                ("arm", "gnu", "eabi") => cands.push("arm-linux-gnueabi-g++".to_string()),
                ("x86", "musl", _) => cands.push("i686-linux-musl-g++".to_string()),
                ("x86", "gnu", _) => cands.push("i686-linux-gnu-g++".to_string()),
                _ => {}
            }
            for cand in cands {
                if Command::new(&cand).arg("--version").output().is_ok() {
                    return (cand, Vec::new());
                }
            }
            if Command::new("clang++").arg("--version").output().is_ok() {
                ("clang++".to_string(), Vec::new())
            } else if let Ok(v) = env::var("CXX") {
                parse_tool_command(&v, windows_mode).unwrap_or_else(|| ("c++".to_string(), Vec::new()))
            } else {
                ("c++".to_string(), Vec::new())
            }
        } else if target_os == "macos" {
            ("clang++".to_string(), Vec::new())
        } else {
            ("c++".to_string(), Vec::new())
        }
    });

    for key in [&cxxflags_under_key, &cxxflags_dash_key, "TARGET_CXXFLAGS"] {
        if let Ok(v) = env::var(key) {
            let extra = split_command_tokens(&v, windows_mode);
            if !extra.is_empty() {
                args.extend(extra);
                break;
            }
        }
    }

    let base = Path::new(&cxx_bin)
        .file_name()
        .and_then(|s| s.to_str())
        .unwrap_or(&cxx_bin)
        .to_ascii_lowercase();
    if target != host && base.contains("clang") && !args.iter().any(|a| a.starts_with("--target=") || a == "-target") {
        let clang_target = if target == "wasm32-unknown-unknown" {
            "wasm32-wasi".to_string()
        } else {
            target.to_string()
        };
        args.push(format!("--target={clang_target}"));
    }
    if target_arch == "wasm32" && !args.iter().any(|a| a.starts_with("--sysroot")) {
        let sysroot_opt = env::var("WASI_SYSROOT")
            .ok()
            .map(PathBuf::from)
            .filter(|p| p.is_dir())
            .or_else(|| {
                env::var("WASI_SDK_PATH")
                    .ok()
                    .map(|p| PathBuf::from(p).join("share/wasi-sysroot"))
                    .filter(|p| p.is_dir())
            })
            .or_else(|| {
                for cand in ["/opt/wasi-sdk/share/wasi-sysroot", "/usr/share/wasi-sysroot"] {
                    let p = PathBuf::from(cand);
                    if p.is_dir() {
                        return Some(p);
                    }
                }
                None
            });
        if let Some(sr) = sysroot_opt {
            args.push(format!("--sysroot={}", sr.display()));
        }
    }

    (cxx_bin, args)
}

fn select_ar_tool(target: &str, host: &str, target_arch: &str) -> String {
    let target_under = target.replace('-', "_");
    let ar_under_key = format!("AR_{target_under}");
    let ar_dash_key = format!("AR_{target}");
    println!("cargo:rerun-if-env-changed={ar_under_key}");
    println!("cargo:rerun-if-env-changed={ar_dash_key}");
    println!("cargo:rerun-if-env-changed=TARGET_AR");
    println!("cargo:rerun-if-env-changed=AR");

    for key in [&ar_under_key, &ar_dash_key, "TARGET_AR"] {
        if let Ok(v) = env::var(key) {
            let trimmed = v.trim();
            if !trimmed.is_empty() {
                return trimmed.to_string();
            }
        }
    }
    if target == host {
        if let Ok(v) = env::var("AR") {
            let trimmed = v.trim();
            if !trimmed.is_empty() {
                return trimmed.to_string();
            }
        }
    } else if target_arch == "wasm32" {
        for cand in ["llvm-ar-20", "llvm-ar-19", "llvm-ar-18", "llvm-ar"] {
            if Command::new(cand).arg("--version").output().is_ok() {
                return cand.to_string();
            }
        }
    } else {
        let prefixed = format!("{target}-ar");
        if Command::new(&prefixed).arg("--version").output().is_ok() {
            return prefixed;
        }
    }
    "ar".to_string()
}

fn main() {
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").expect("CARGO_MANIFEST_DIR"));
    let out_dir = PathBuf::from(env::var("OUT_DIR").expect("OUT_DIR"));
    let target = env::var("TARGET").unwrap_or_default();
    let host = env::var("HOST").unwrap_or_default();
    let target_arch = env::var("CARGO_CFG_TARGET_ARCH").unwrap_or_default();
    let target_os = env::var("CARGO_CFG_TARGET_OS").unwrap_or_default();
    let target_env = env::var("CARGO_CFG_TARGET_ENV").unwrap_or_default();
    let target_abi = env::var("CARGO_CFG_TARGET_ABI").unwrap_or_default();

    println!("cargo:rerun-if-env-changed=BOBCAT_LIB_DIR");
    println!("cargo:rerun-if-env-changed=BOBCAT_STATIC");
    println!("cargo:rerun-if-env-changed=BOBCAT_RUST_WERROR");
    println!("cargo:rerun-if-env-changed=BOBCAT_RUST_STACK_USAGE");
    println!("cargo:rerun-if-env-changed=CXX");
    println!("cargo:rerun-if-env-changed=AR");

    let build_soft_decision = env::var_os("CARGO_FEATURE_SOFT_DECISION").is_some();

    if let Ok(lib_dir) = env::var("BOBCAT_LIB_DIR") {
        let force_static = env::var("BOBCAT_STATIC").ok().as_deref() == Some("1");
        let artifact_path =
            resolve_prebuilt_artifact(&lib_dir, "bobcat", force_static, &target_os, &target_env);
        println!("cargo:rerun-if-changed={}", artifact_path.display());
        probe_prebuilt_abi_symbol(
            &out_dir,
            &lib_dir,
            &artifact_path,
            force_static,
            &target,
            &host,
            &target_arch,
            &target_os,
            &target_env,
            &target_abi,
        );
        if build_soft_decision {
            let sd_artifact = resolve_prebuilt_artifact(
                &lib_dir,
                "bobcat_soft_decision",
                force_static,
                &target_os,
                &target_env,
            );
            println!("cargo:rerun-if-changed={}", sd_artifact.display());
        }
        println!("cargo:rustc-link-search=native={lib_dir}");
        if force_static {
            let fec_stem = artifact_path
                .file_stem()
                .and_then(|s| s.to_str())
                .unwrap_or("bobcat_static")
                .trim_start_matches("lib");
            println!("cargo:rustc-link-lib=static={fec_stem}");
            if build_soft_decision {
                println!("cargo:rustc-link-lib=static=bobcat_soft_decision_static");
            }
            let is_apple = matches!(target_os.as_str(), "macos" | "ios" | "tvos" | "watchos" | "visionos");
            if is_apple || matches!(target_os.as_str(), "android" | "freebsd" | "openbsd") {
                println!("cargo:rustc-link-lib=c++");
            } else if !matches!(target_os.as_str(), "windows" | "wasm32" | "wasm64" | "unknown") {
                println!("cargo:rustc-link-lib=stdc++");
            }
        } else {
            println!("cargo:rustc-link-lib=dylib=bobcat");
            if build_soft_decision {
                println!("cargo:rustc-link-lib=dylib=bobcat_soft_decision");
            }
        }
        return;
    }

    if target_env == "msvc" {
        panic!(
            "MSVC builds require prebuilt Bobcat binaries via BOBCAT_LIB_DIR \
             (per-TU GCC/Clang SIMD isolation flags require GCC or Clang)."
        );
    }

    let repo_root = {
        let staged_u = manifest_dir.join("_csrc");
        let staged_c = manifest_dir.join("csrc");
        if staged_u.join("include/bobcat/bobcat.h").is_file() {
            staged_u
        } else if staged_c.join("include/bobcat/bobcat.h").is_file() {
            staged_c
        } else if manifest_dir.parent().and_then(|p| p.file_name()) == Some(std::ffi::OsStr::new("package")) {
            panic!(
                "Bundled _csrc not found under {} during cargo package/publish verification. Run bindings/rust/stage_csrc.sh first.",
                manifest_dir.display()
            );
        } else {
            manifest_dir
                .join("../../..")
                .canonicalize()
                .expect("locate Bobcat repository root")
        }
    };

    let inc_dir = repo_root.join("include");
    let src_dir = repo_root.join("src");
    let root_cmake = repo_root.join("CMakeLists.txt");
    let isa_cmake = repo_root.join("cmake/BobcatISA.cmake");
    println!("cargo:rerun-if-changed={}", root_cmake.display());
    println!("cargo:rerun-if-changed={}", isa_cmake.display());
    emit_rerun_tree(&inc_dir);
    emit_rerun_tree(&src_dir);

    let (cxx, cxx_extra_args) =
        select_cxx_compiler(&target, &host, &target_arch, &target_os, &target_env, &target_abi);
    let ar = select_ar_tool(&target, &host, &target_arch);
    let enable_werror = env::var("BOBCAT_RUST_WERROR").ok().as_deref() == Some("1");
    let enable_stack_usage = env::var("BOBCAT_RUST_STACK_USAGE").ok().as_deref() == Some("1");
    let target_features = env::var("CARGO_CFG_TARGET_FEATURE").unwrap_or_default();
    let has_wasm_simd128 = target_arch == "wasm32"
        && target_features.split(',').any(|f| f.trim() == "simd128")
        && !cxx_extra_args.iter().any(|f| f == "-mno-simd128");

    let obj_dir = out_dir.join("bobcat_objs");
    let _ = fs::remove_dir_all(&obj_dir);
    fs::create_dir_all(&obj_dir).expect("create bobcat_objs dir");
    let wasm_gen_dir = out_dir.join("bobcat_wasm_gen");
    let _ = fs::remove_dir_all(&wasm_gen_dir);
    if has_wasm_simd128 {
        fs::create_dir_all(&wasm_gen_dir).expect("create bobcat_wasm_gen dir");
    }

    let is_clang = detect_is_clang(&cxx, &target_os);
    let mut isa_cfg =
        parse_bobcat_isa_cmake(&isa_cmake, &target_arch, &target_os, is_clang, has_wasm_simd128);
    if matches!(target_arch.as_str(), "x86_64" | "aarch64" | "wasm32") {
        assert!(
            !isa_cfg.baseline_flags.is_empty(),
            "parsed empty baseline ISA flags for {target_arch}"
        );
    }

    let fec_priv_inc = src_dir.join("fec");
    let sd_priv_inc = src_dir.join("soft_decision");

    // 1. Primary BOBCAT_2.0 Arbitrary-(n, k) Bit-FEC (`src/fec`)
    let mut fec_core_sources: Vec<String> = Vec::new();
    let fec_sources_cmake = fec_priv_inc.join("sources.cmake");
    if fec_sources_cmake.is_file() {
        parse_sources_cmake_var(&fec_sources_cmake, "BOBCAT_FEC_CORE_SOURCES", &mut fec_core_sources);
    }
    if fec_core_sources.is_empty() {
        fec_core_sources.push("src/fec/api.cpp".to_string());
        fec_core_sources.push("src/fec/bobcat_fec_scalar.cpp".to_string());
    }

    let mut fec_simd_tus: Vec<SimdTu> = Vec::new();
    let fec_simd_cmake = fec_priv_inc.join("simd.cmake");
    if fec_simd_cmake.is_file() {
        parse_simd_cmake(
            &fec_simd_cmake,
            "bobcat_add_fec_simd_tu",
            "bobcat_add_fec_wasm_tu",
            &fec_priv_inc,
            &repo_root,
            &wasm_gen_dir,
            &target_arch,
            &target_os,
            is_clang,
            has_wasm_simd128,
            &isa_cfg.vars,
            &mut fec_simd_tus,
        );
    }

    // 2. Companion BOBCAT_SOFT_DECISION_1.0 Standards Suite (`src/soft_decision`)
    let mut sd_core_sources: Vec<String> = Vec::new();
    let mut sd_simd_tus: Vec<SimdTu> = Vec::new();
    if build_soft_decision {
        if root_cmake.is_file() {
            parse_sources_cmake_var(&root_cmake, "BOBCAT_SD_CORE_SOURCES", &mut sd_core_sources);
        }
        if sd_core_sources.is_empty() {
            sd_core_sources.extend(
                [
                    "src/soft_decision/core/api.cpp",
                    "src/soft_decision/core/dispatch.cpp",
                    "src/soft_decision/core/commit.cpp",
                    "src/soft_decision/core/plan.cpp",
                    "src/soft_decision/verify/api.cpp",
                    "src/soft_decision/verify/posterior.cpp",
                    "src/soft_decision/verify/calibration.cpp",
                    "src/soft_decision/kernels/bobcat_kernels_scalar.cpp",
                ]
                .into_iter()
                .map(str::to_string),
            );
        }

        for m in parse_root_modules(&root_cmake) {
            let live_api = format!("src/soft_decision/{m}/api.cpp");
            if repo_root.join(&live_api).is_file() {
                sd_core_sources.push(live_api);
            } else {
                sd_core_sources.push(format!("src/soft_decision/core/deferred/{m}.cpp"));
            }
        }

        if root_cmake.is_file() {
            parse_simd_cmake(
                &root_cmake,
                "bobcat_add_sd_simd_tu",
                "bobcat_add_sd_wasm_tu",
                &sd_priv_inc,
                &repo_root,
                &wasm_gen_dir,
                &target_arch,
                &target_os,
                is_clang,
                has_wasm_simd128,
                &isa_cfg.vars,
                &mut sd_simd_tus,
            );
        }

        if let Ok(entries) = fs::read_dir(&sd_priv_inc) {
            let mut subdirs: Vec<PathBuf> = entries
                .flatten()
                .map(|e| e.path())
                .filter(|p| p.is_dir())
                .collect();
            subdirs.sort();

            for sub in &subdirs {
                let sources_cmake = sub.join("sources.cmake");
                if sources_cmake.is_file() {
                    parse_sources_cmake_var(&sources_cmake, "BOBCAT_SD_CORE_SOURCES", &mut sd_core_sources);
                }
                let simd_cmake = sub.join("simd.cmake");
                if simd_cmake.is_file() {
                    parse_simd_cmake(
                        &simd_cmake,
                        "bobcat_add_sd_simd_tu",
                        "bobcat_add_sd_wasm_tu",
                        &sd_priv_inc,
                        &repo_root,
                        &wasm_gen_dir,
                        &target_arch,
                        &target_os,
                        is_clang,
                        has_wasm_simd128,
                        &isa_cfg.vars,
                        &mut sd_simd_tus,
                    );
                }
            }
        }
    }

    if matches!(target_arch.as_str(), "x86_64" | "aarch64") || has_wasm_simd128 {
        assert!(
            !fec_simd_tus.is_empty(),
            "parsed zero FEC SIMD TUs from src/fec/simd.cmake for {target_arch}"
        );
        if build_soft_decision {
            assert!(
                !sd_simd_tus.is_empty(),
                "parsed zero Soft-Decision SIMD TUs from CMakeLists.txt / src/soft_decision/*/simd.cmake for {target_arch}"
            );
        }
    }

    let mut seen_fec_core = BTreeSet::new();
    fec_core_sources.retain(|p| seen_fec_core.insert(p.clone()));
    let mut seen_fec_simd = BTreeSet::new();
    fec_simd_tus.retain(|t| seen_fec_simd.insert(t.rel_path.clone()));

    let mut seen_sd_core = BTreeSet::new();
    sd_core_sources.retain(|p| seen_sd_core.insert(p.clone()));
    let mut seen_sd_simd = BTreeSet::new();
    sd_simd_tus.retain(|t| seen_sd_simd.insert(t.rel_path.clone()));

    if !matches!(target_os.as_str(), "macos" | "ios" | "tvos" | "watchos" | "visionos") {
        isa_cfg.common_flags.retain(|f| f != "-mcpu=generic");
        isa_cfg.baseline_flags.retain(|f| f != "-mcpu=generic");
        for tu in &mut fec_simd_tus {
            tu.flags.retain(|f| f != "-mcpu=generic");
        }
        for tu in &mut sd_simd_tus {
            tu.flags.retain(|f| f != "-mcpu=generic");
        }
    } else if target_arch == "aarch64" && is_clang && !isa_cfg.baseline_flags.iter().any(|f| f == "-mcpu=generic") {
        isa_cfg.common_flags.push("-mcpu=generic".to_string());
    }

    let mut fec_dispatch_defs = vec!["BOBCAT_HAS_FEC_SCALAR=1".to_string()];
    let mut sd_dispatch_defs: Vec<String> = Vec::new();
    let mut jobs: Vec<CompileJob> = Vec::new();
    let mut objs: Vec<PathBuf> = Vec::new();

    for tu in &fec_simd_tus {
        let src = tu
            .src_override
            .clone()
            .unwrap_or_else(|| repo_root.join(&tu.rel_path));
        if src.is_file() {
            let obj_name = tu.rel_path.replace('/', "_").replace(".cpp", ".o");
            let obj = obj_dir.join(obj_name);
            fec_dispatch_defs.push(tu.define.clone());
            objs.push(obj.clone());
            jobs.push(CompileJob {
                src,
                obj,
                priv_inc_dir: tu.priv_inc_dir.clone(),
                defs: Vec::new(),
                flags: tu.flags.clone(),
            });
        }
    }

    let fec_simd_count = jobs.len();
    for rel in &fec_core_sources {
        let src = repo_root.join(rel);
        if src.is_file() {
            let obj_name = rel.replace('/', "_").replace(".cpp", ".o");
            let obj = obj_dir.join(obj_name);
            objs.push(obj.clone());
            jobs.push(CompileJob {
                src,
                obj,
                priv_inc_dir: fec_priv_inc.clone(),
                defs: fec_dispatch_defs.clone(),
                flags: isa_cfg.baseline_flags.clone(),
            });
        }
    }

    // Keep the FEC assertion and vectorization contract aligned with CMake.
    // The jobs collected so far belong exclusively to the primary library.
    let release_build = env::var("PROFILE").as_deref() == Ok("release");
    let gcc_release = release_build && !is_clang && matches!(target_arch.as_str(), "x86_64" | "aarch64");
    let fallback_flags = |variable: &str| -> Vec<String> {
        let text = fs::read_to_string(&fec_sources_cmake).expect("read FEC compiler flags");
        for stmt in parse_cmake_statements(&text) {
            let mut words = stmt.args.split_whitespace();
            if stmt.cmd == "set" && words.next() == Some(variable) {
                return words.map(str::to_string).collect();
            }
        }
        panic!("missing {variable} in src/fec/sources.cmake");
    };
    for (index, job) in jobs.iter_mut().enumerate() {
        job.flags.extend([
            "-UNDEBUG".to_string(),
            "-fno-strict-aliasing".to_string(),
            "-fno-tree-vectorize".to_string(),
            "-fno-tree-slp-vectorize".to_string(),
        ]);
        if gcc_release {
            match job.src.file_name().and_then(|name| name.to_str()) {
                Some("bobcat_fec_scalar.cpp") => job.flags.extend(fallback_flags("BOBCAT_FEC_SCALAR_FLAGS")),
                Some("bobcat_fec_avx2.cpp" | "bobcat_fec_ssse3.cpp") => {
                    job.flags.extend(fallback_flags("BOBCAT_FEC_NARROW_FLAGS"));
                }
                _ => {}
            }
        }
        if index >= fec_simd_count || is_clang {
            continue;
        }
        if release_build && target_arch == "x86_64" {
            job.defs.push("BOBCAT_FEC_GCC_X86_RELEASE=1".to_string());
        }
        if target_arch == "aarch64" {
            job.flags.extend((8..=15).map(|reg| format!("-ffixed-v{reg}")));
        }
    }

    for tu in &sd_simd_tus {
        let src = tu
            .src_override
            .clone()
            .unwrap_or_else(|| repo_root.join(&tu.rel_path));
        if src.is_file() {
            let obj_name = tu.rel_path.replace('/', "_").replace(".cpp", ".o");
            let obj = obj_dir.join(obj_name);
            sd_dispatch_defs.push(tu.define.clone());
            objs.push(obj.clone());
            jobs.push(CompileJob {
                src,
                obj,
                priv_inc_dir: tu.priv_inc_dir.clone(),
                defs: Vec::new(),
                flags: tu.flags.clone(),
            });
        }
    }

    for rel in &sd_core_sources {
        let src = repo_root.join(rel);
        if src.is_file() {
            let obj_name = rel.replace('/', "_").replace(".cpp", ".o");
            let obj = obj_dir.join(obj_name);
            objs.push(obj.clone());
            jobs.push(CompileJob {
                src,
                obj,
                priv_inc_dir: sd_priv_inc.clone(),
                defs: sd_dispatch_defs.clone(),
                flags: isa_cfg.baseline_flags.clone(),
            });
        }
    }

    write_compile_commands(
        &out_dir,
        &cxx,
        &cxx_extra_args,
        &target_arch,
        &isa_cfg.common_flags,
        enable_werror,
        enable_stack_usage,
        &inc_dir,
        &jobs,
    );
    run_jobs_parallel(
        &cxx,
        &cxx_extra_args,
        &target_arch,
        &isa_cfg.common_flags,
        enable_werror,
        enable_stack_usage,
        &inc_dir,
        &jobs,
    );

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
    let is_apple = matches!(target_os.as_str(), "macos" | "ios" | "tvos" | "watchos" | "visionos");
    if is_apple || matches!(target_os.as_str(), "android" | "freebsd" | "openbsd") {
        println!("cargo:rustc-link-lib=c++");
    } else if !matches!(target_os.as_str(), "windows" | "wasm32" | "wasm64" | "unknown") {
        println!("cargo:rustc-link-lib=stdc++");
    }
}
