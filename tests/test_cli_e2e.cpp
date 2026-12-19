#include <cassert>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {

struct CmdResult {
    int exit_code = -1;
    std::string stdout_text;
    std::string stderr_text;
};

std::string trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string read_all_fd(int fd) {
    std::string out;
    char buf[4096];
    while (true) {
        ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n <= 0) break;
        out.append(buf, static_cast<size_t>(n));
    }
    return out;
}

CmdResult run_cmd(const std::vector<std::string>& args) {
    int out_pipe[2]{-1, -1};
    int err_pipe[2]{-1, -1};
    if (::pipe(out_pipe) != 0 || ::pipe(err_pipe) != 0) {
        throw std::runtime_error("pipe() failed");
    }

    pid_t pid = ::fork();
    if (pid < 0) {
        throw std::runtime_error("fork() failed");
    }

    if (pid == 0) {
        ::dup2(out_pipe[1], STDOUT_FILENO);
        ::dup2(err_pipe[1], STDERR_FILENO);
        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        ::close(err_pipe[0]);
        ::close(err_pipe[1]);

        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (const auto& a : args) {
            argv.push_back(const_cast<char*>(a.c_str()));
        }
        argv.push_back(nullptr);
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }

    ::close(out_pipe[1]);
    ::close(err_pipe[1]);
    CmdResult res;
    res.stdout_text = read_all_fd(out_pipe[0]);
    res.stderr_text = read_all_fd(err_pipe[0]);
    ::close(out_pipe[0]);
    ::close(err_pipe[0]);

    int status = 0;
    ::waitpid(pid, &status, 0);
    if (WIFEXITED(status)) {
        res.exit_code = WEXITSTATUS(status);
    } else {
        res.exit_code = -1;
    }
    return res;
}

void write_file(const fs::path& p, const std::string& content) {
    std::ofstream ofs(p);
    assert(ofs.is_open());
    ofs << content;
}

std::string read_file(const fs::path& p) {
    std::ifstream ifs(p);
    assert(ifs.is_open());
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

std::vector<std::string> split_char(const std::string& s, char delim) {
    std::vector<std::string> parts;
    std::istringstream iss(s);
    std::string tok;
    while (std::getline(iss, tok, delim)) {
        parts.push_back(tok);
    }
    return parts;
}

// Minimal strict JSON parser (objects, arrays, strings, numbers, bool, null) for §8.4 checks.
struct JsonVal {
    enum class Kind { Null, Bool, Number, String, Array, Object };
    Kind kind = Kind::Null;
    bool b = false;
    double num = 0.0;
    int64_t i64 = 0;
    std::string str;
    std::vector<JsonVal> arr;
    std::map<std::string, JsonVal> obj;

    bool has(const std::string& k) const {
        return kind == Kind::Object && obj.find(k) != obj.end();
    }
    const JsonVal& at(const std::string& k) const {
        assert(has(k));
        return obj.at(k);
    }
};

class MiniJsonParser {
public:
    explicit MiniJsonParser(const std::string& s) : s_(s) {}

    JsonVal parse() {
        skip_ws();
        JsonVal v = parse_val();
        skip_ws();
        assert(pos_ == s_.size());
        return v;
    }

private:
    void skip_ws() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }

    char peek() const {
        assert(pos_ < s_.size());
        return s_[pos_];
    }

    void expect(char c) {
        assert(pos_ < s_.size() && s_[pos_] == c);
        ++pos_;
    }

    std::string parse_string() {
        expect('"');
        std::string out;
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return out;
            if (c == '\\') {
                assert(pos_ < s_.size());
                char e = s_[pos_++];
                switch (e) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    default:   assert(false && "Unsupported JSON escape");
                }
            } else {
                out.push_back(c);
            }
        }
        assert(false && "Unterminated JSON string");
        return "";
    }

    JsonVal parse_number() {
        size_t start = pos_;
        if (s_[pos_] == '-') ++pos_;
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        std::string tok = s_.substr(start, pos_ - start);
        JsonVal v;
        v.kind = JsonVal::Kind::Number;
        v.num = std::stod(tok);
        v.i64 = static_cast<int64_t>(std::llround(v.num));
        return v;
    }

    JsonVal parse_array() {
        expect('[');
        JsonVal v;
        v.kind = JsonVal::Kind::Array;
        skip_ws();
        if (peek() == ']') {
            ++pos_;
            return v;
        }
        while (true) {
            skip_ws();
            v.arr.push_back(parse_val());
            skip_ws();
            if (peek() == ']') {
                ++pos_;
                return v;
            }
            expect(',');
        }
    }

    JsonVal parse_object() {
        expect('{');
        JsonVal v;
        v.kind = JsonVal::Kind::Object;
        skip_ws();
        if (peek() == '}') {
            ++pos_;
            return v;
        }
        while (true) {
            skip_ws();
            std::string key = parse_string();
            skip_ws();
            expect(':');
            skip_ws();
            v.obj[key] = parse_val();
            skip_ws();
            if (peek() == '}') {
                ++pos_;
                return v;
            }
            expect(',');
        }
    }

    JsonVal parse_val() {
        skip_ws();
        char c = peek();
        if (c == '{') return parse_object();
        if (c == '[') return parse_array();
        if (c == '"') {
            JsonVal v;
            v.kind = JsonVal::Kind::String;
            v.str = parse_string();
            return v;
        }
        if (c == 't') {
            assert(s_.compare(pos_, 4, "true") == 0);
            pos_ += 4;
            JsonVal v;
            v.kind = JsonVal::Kind::Bool;
            v.b = true;
            return v;
        }
        if (c == 'f') {
            assert(s_.compare(pos_, 5, "false") == 0);
            pos_ += 5;
            JsonVal v;
            v.kind = JsonVal::Kind::Bool;
            v.b = false;
            return v;
        }
        if (c == 'n') {
            assert(s_.compare(pos_, 4, "null") == 0);
            pos_ += 4;
            return JsonVal{};
        }
        return parse_number();
    }

    const std::string& s_;
    size_t pos_ = 0;
};

struct DetRow {
    std::string fid;
    std::string line;
    std::string ftype;
    std::string vstr;
};

struct ParsedTextReport {
    std::map<std::string, std::string> kv;
    std::vector<DetRow> det_rows;
    std::vector<std::pair<std::string, std::string>> vectors;
};

ParsedTextReport parse_text_report(const fs::path& path) {
    static const std::regex key_val_re(R"(^\s*([A-Za-z0-9 ()/_-]+?)\s*:\s*(.+)$)");
    ParsedTextReport r;
    std::ifstream ifs(path);
    assert(ifs.is_open());

    bool in_det = false;
    bool in_vec = false;
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("5. DETECTION TABLE", 0) == 0) {
            in_det = true;
            in_vec = false;
            continue;
        }
        if (line.rfind("APPENDIX A: TEST VECTORS", 0) == 0) {
            in_det = false;
            in_vec = true;
            continue;
        }
        if (in_vec) {
            std::istringstream iss(line);
            std::string vid, pat;
            if (iss >> vid >> pat) {
                std::string extra;
                assert(!(iss >> extra));
                r.vectors.emplace_back(vid, pat);
            }
            continue;
        }
        if (in_det) {
            if (line.rfind("Fault id", 0) == 0) continue;
            if (line.find('|') != std::string::npos) {
                auto cols = split_char(line, '|');
                assert(cols.size() == 4);
                r.det_rows.push_back(DetRow{trim(cols[0]), trim(cols[1]), trim(cols[2]), trim(cols[3])});
            }
            continue;
        }
        std::smatch m;
        if (std::regex_match(line, m, key_val_re)) {
            r.kv[trim(m[1].str())] = trim(m[2].str());
        }
    }
    return r;
}

void verify_report_pair(const fs::path& txt_path, const fs::path& json_path, bool expect_no_drop = false) {
    ParsedTextReport rep = parse_text_report(txt_path);
    JsonVal js = MiniJsonParser(read_file(json_path)).parse();

    // Required top-level JSON keys (§8.4)
    for (const char* k : {"circuit", "faults", "atpg", "coverage", "detection_table", "vectors"}) {
        assert(js.has(k));
    }

    // Required text report keys parsed cleanly by §8.1 regex
    const char* required_keys[] = {
        "Netlist", "Date",
        "Primary inputs", "Primary outputs", "Gates", "Gate types", "Nets", "Lines", "Levels (max depth)",
        "Uncollapsed faults", "Uncollapsed SA0", "Uncollapsed SA1", "Collapsing method",
        "Collapsed faults", "Collapsed SA0", "Collapsed SA1", "Evaluated list",
        "Algorithm", "Seed", "Backtrack limit", "Time limit (s)",
        "Patterns (before compaction)", "Patterns (after compaction)",
        "Faults detected", "Undetectable", "Aborted", "CPU time (s)",
        "Fault coverage (FC)", "Test coverage (TC)", "ATPG effectiveness (AE)",
        "SA0 fault coverage", "SA1 fault coverage",
        "Coverage by driver type", "Coverage by level",
    };
    for (const char* rk : required_keys) {
        assert(rep.kv.find(rk) != rep.kv.end());
    }

    // §8.3 consistency checks on parsed text + JSON
    const JsonVal& c = js.at("circuit");
    const JsonVal& fl = js.at("faults");
    const JsonVal& at = js.at("atpg");

    int64_t pis = c.at("primary_inputs").i64;
    int64_t gates = c.at("gates").i64;
    int64_t nets = c.at("nets").i64;
    int64_t lines = c.at("lines").i64;
    assert(std::stoll(rep.kv.at("Primary inputs")) == pis);
    assert(std::stoll(rep.kv.at("Gates")) == gates);

    int64_t gsum = 0;
    for (const auto& [k, v] : c.at("gate_types").obj) {
        (void)k;
        gsum += v.i64;
    }
    assert(gsum == gates);
    assert(nets == pis + gates);
    assert(fl.at("uncollapsed").i64 == 2 * lines);
    assert(fl.at("uncollapsed_sa0").i64 + fl.at("uncollapsed_sa1").i64 == fl.at("uncollapsed").i64);
    assert(fl.at("collapsed_sa0").i64 + fl.at("collapsed_sa1").i64 == fl.at("collapsed").i64);

    int64_t eval_total = (fl.at("evaluated_list").str == "collapsed")
                             ? fl.at("collapsed").i64
                             : fl.at("uncollapsed").i64;
    assert(at.at("detected").i64 + at.at("undetectable").i64 + at.at("aborted").i64 == eval_total);
    assert(static_cast<int64_t>(rep.det_rows.size()) == eval_total);
    assert(static_cast<int64_t>(js.at("detection_table").arr.size()) == eval_total);
    assert(static_cast<int64_t>(rep.vectors.size()) == at.at("patterns_after_compaction").i64);
    assert(static_cast<int64_t>(js.at("vectors").arr.size()) == at.at("patterns_after_compaction").i64);

    std::set<std::string> vec_ids;
    for (const auto& [vid, pat] : rep.vectors) {
        assert(static_cast<int64_t>(pat.size()) == pis);
        for (char ch : pat) assert(ch == '0' || ch == '1');
        vec_ids.insert(vid);
    }

    int64_t det_count = 0;
    for (const auto& row : rep.det_rows) {
        assert(row.line.find("...") == std::string::npos);
        assert(row.vstr.find("...") == std::string::npos);
        if (row.vstr != "UNDETECTABLE" && row.vstr != "ABORTED" && row.vstr != "UNDETECTED") {
            ++det_count;
            auto vlist = split_char(row.vstr, ',');
            if (!expect_no_drop) {
                assert(vlist.size() == 1);
            }
            for (const auto& v : vlist) {
                assert(vec_ids.count(v) == 1);
            }
        }
    }
    assert(det_count == at.at("detected").i64);
}

std::vector<std::string> normalize_report_lines(const fs::path& p) {
    std::vector<std::string> out;
    std::ifstream ifs(p);
    assert(ifs.is_open());
    std::string line;
    while (std::getline(ifs, line)) {
        if (line.rfind("Date", 0) == 0 || line.rfind("CPU time", 0) == 0) continue;
        out.push_back(line);
    }
    return out;
}

} // namespace

int main() {
    std::string tmpl = (fs::temp_directory_path() / "fatag_e2e_XXXXXX").string();
    char* created = ::mkdtemp(tmpl.data());
    assert(created != nullptr);
    const fs::path tmp(created);

    struct Cleanup {
        fs::path dir;
        ~Cleanup() {
            std::error_code ec;
            fs::remove_all(dir, ec);
        }
    } cleanup{tmp};

    const fs::path out_fail = tmp / "should_not_exist.txt";
    const fs::path json_fail = tmp / "should_not_exist.json";

    // 1. Exit codes 1, 2, 3 and zero partial report output (§5.3)
    {
        auto r = run_cmd({"./fata-g", "--mode", "faultsim", "benchmarks/iscas85/c17.bench",
                          "--out", out_fail.string(), "--json", json_fail.string()});
        assert(r.exit_code == 1 && r.stderr_text.rfind("ERROR ", 0) == 0);
        assert(!fs::exists(out_fail) && !fs::exists(json_fail));

        fs::path bad_syn = tmp / "bad_syn.bench";
        write_file(bad_syn, "INPUT(a)\nINPUT(b)\nOUTPUT(y)\ny = BOGUS(a, b)\n");
        r = run_cmd({"./fata-g", bad_syn.string(), "--out", out_fail.string(), "--json", json_fail.string()});
        assert(r.exit_code == 2 && r.stderr_text.find("ERROR E01 line 4:") != std::string::npos);
        assert(!fs::exists(out_fail) && !fs::exists(json_fail));

        fs::path bad_sem = tmp / "bad_sem.bench";
        write_file(bad_sem, "INPUT(a)\nOUTPUT(y)\ny = AND(a, y)\n");
        r = run_cmd({"./fata-g", bad_sem.string(), "--out", out_fail.string(), "--json", json_fail.string()});
        assert(r.exit_code == 3 && r.stderr_text.find("ERROR E07 line 3:") != std::string::npos);
        assert(!fs::exists(out_fail) && !fs::exists(json_fail));
    }

    // 2. Fixed-seed determinism check on c17 & c432
    for (const char* name : {"c17", "c432"}) {
        fs::path t1 = tmp / (std::string(name) + "_1.txt");
        fs::path j1 = tmp / (std::string(name) + "_1.json");
        fs::path t2 = tmp / (std::string(name) + "_2.txt");
        fs::path j2 = tmp / (std::string(name) + "_2.json");
        std::string bench = std::string("benchmarks/iscas85/") + name + ".bench";

        for (const auto& [t, j] : std::vector<std::pair<fs::path, fs::path>>{{t1, j1}, {t2, j2}}) {
            auto r = run_cmd({"./fata-g", bench, "--seed", "7", "--out", t.string(), "--json", j.string()});
            assert(r.exit_code == 0);
            verify_report_pair(t, j);
        }
        assert(normalize_report_lines(t1) == normalize_report_lines(t2));
    }

    // 3. --mode faultsim, --vectors with X bits, --fill zero, --collapse none, --no-drop
    {
        fs::path vec_path = tmp / "c17.vecs";
        write_file(vec_path, "# test vectors\n00000\n11111\n10X01\n01010\n");
        fs::path tf = tmp / "fs.txt";
        fs::path jf = tmp / "fs.json";
        auto r = run_cmd({
            "./fata-g", "benchmarks/iscas85/c17.bench",
            "--mode", "faultsim", "--vectors", vec_path.string(),
            "--collapse", "none", "--fill", "zero", "--no-drop",
            "--out", tf.string(), "--json", jf.string()
        });
        assert(r.exit_code == 0);
        verify_report_pair(tf, jf, true);
    }

    // 4. ASan/UBSan end-to-end on c17, c432, c499, c880, c1908 (FR8)
    for (const char* name : {"c17", "c432", "c499", "c880", "c1908"}) {
        fs::path ta = tmp / (std::string(name) + "_asan.txt");
        fs::path ja = tmp / (std::string(name) + "_asan.json");
        std::string bench = std::string("benchmarks/iscas85/") + name + ".bench";
        auto r = run_cmd({"./fata-g-asan", bench, "--out", ta.string(), "--json", ja.string()});
        assert(r.exit_code == 0);
        verify_report_pair(ta, ja);
    }

    std::cout << "Pure C++20 end-to-end CLI, §8.1/§8.3/§8.4 report, determinism, and ASan tests passed!\n";
    return 0;
}
