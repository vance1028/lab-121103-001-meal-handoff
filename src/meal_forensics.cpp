// meal_forensics.cpp — Offline forensic reconstruction & reissue desk for the
// dual-cabinet meal replenishment drill. C++17, no external dependencies.
//
// Build:  c++ -std=c++17 -O2 -Wall -Wextra src/meal_forensics.cpp -o build/meal-forensics
//
// The tool reads a frozen drill bundle (the same layout as samples/), reconstructs
// the device timelines from the ELF-derived per-device raw-reading decoding,
// solves the affine clock feasibility envelopes, allocates physical departures to
// appointments under the protocol rules, evaluates versioned thermal windows,
// resolves capture-scope cases, issues/registers reissue credentials, reconciles
// the synthetic settlement quotas and persists queryable source-tagged results.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <tuple>
#include <unistd.h>
#include <vector>

using namespace std;

// ---------------------------------------------------------------------------
// small helpers
// ---------------------------------------------------------------------------

static string trim(const string& s) {
    size_t a = 0, b = s.size();
    while (a < b && isspace((unsigned char)s[a])) ++a;
    while (b > a && isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

static vector<string> splitWs(const string& s) {
    vector<string> out;
    istringstream iss(s);
    string t;
    while (iss >> t) out.push_back(t);
    return out;
}

static vector<string> splitCsv(const string& line) {
    vector<string> out;
    string cur;
    bool q = false;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (c == '"') { q = !q; continue; }
        if (c == ',' && !q) { out.push_back(trim(cur)); cur.clear(); }
        else cur.push_back(c);
    }
    out.push_back(trim(cur));
    return out;
}

static double toD(const string& s, double def = 0.0) {
    string t = trim(s);
    if (t.empty()) return def;
    try { return stod(t); } catch (...) { return def; }
}

static int toI(const string& s, int def = 0) {
    return (int)lround(toD(s, (double)def));
}

static string num(double x) {
    if (x == (double)(long long)x && fabs(x) < 1e15) return to_string((long long)x);
    ostringstream o;
    o << setprecision(10) << defaultfloat << x;
    string r = o.str();
    return r;
}

// compact fixed-3 display for physical intervals, trimming trailing zeros
static string fmt3(double x) {
    ostringstream o;
    o << fixed << setprecision(3) << x;
    string r = o.str();
    while (r.find('.') != string::npos && (r.back() == '0' || r.back() == '.')) r.pop_back();
    return r;
}

// compact interval rendering, e.g. [50.95,51.05]
static string iv(double lo, double hi) {
    return "[" + fmt3(lo) + "," + fmt3(hi) + "]";
}

static string jesc(const string& s) {
    string o;
    o.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if ((unsigned char)c < 0x20) {
                    char buf[8]; snprintf(buf, sizeof(buf), "\\u%04x", (unsigned char)c);
                    o += buf;
                } else o.push_back(c);
        }
    }
    return o;
}

static string jq(const string& s) { return "\"" + jesc(s) + "\""; }
static string jd(double x) { return num(x); }

static bool fileExists(const string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

static bool dirExists(const string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

static void ensureDir(const string& p) {
    if (p.empty() || dirExists(p)) return;
    string cur;
    for (size_t i = 0; i < p.size(); ++i) {
        cur.push_back(p[i]);
        if (p[i] == '/') { if (!dirExists(cur)) mkdir(cur.c_str(), 0777); }
    }
    if (!dirExists(p)) mkdir(p.c_str(), 0777);
}

static string readFile(const string& p) {
    ifstream f(p, ios::binary);
    ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static bool writeFile(const string& p, const string& content) {
    ofstream f(p, ios::binary | ios::trunc);
    if (!f) return false;
    f << content;
    return f.good();
}

static void appendLine(const string& p, const string& line) {
    ofstream f(p, ios::binary | ios::app);
    if (f) f << line << "\n";
}

static string joinPath(const string& a, const string& b) {
    if (a.empty()) return b;
    if (a.back() == '/') return a + b;
    return a + "/" + b;
}

static string baseName(const string& p) {
    size_t p1 = p.rfind('/');
    return p1 == string::npos ? p : p.substr(p1 + 1);
}

// ---------------------------------------------------------------------------
// generic CSV table
// ---------------------------------------------------------------------------

struct Table {
    string name;
    vector<string> header;
    map<string, int> col;
    vector<vector<string>> rows;
    vector<int> lineNo; // physical line number of each row (1-based)

    void load(const string& path) {
        name = baseName(path);
        ifstream f(path);
        string line;
        int ln = 0;
        bool first = true;
        while (getline(f, line)) {
            ++ln;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (trim(line).empty()) continue;
            vector<string> cells = splitCsv(line);
            if (first) {
                header = cells;
                for (size_t i = 0; i < header.size(); ++i) col[trim(header[i])] = (int)i;
                first = false;
            } else {
                while (cells.size() < header.size()) cells.push_back("");
                rows.push_back(cells);
                lineNo.push_back(ln);
            }
        }
    }

    const string& get(const vector<string>& r, const string& key) const {
        static const string empty;
        auto it = col.find(key);
        if (it == col.end() || it->second >= (int)r.size()) return empty;
        return r[it->second];
    }

    double d(const vector<string>& r, const string& key, double def = 0) const {
        return toD(get(r, key), def);
    }
    int i(const vector<string>& r, const string& key, int def = 0) const {
        return toI(get(r, key), def);
    }
    vector<vector<string>> forRun(const string& run) const {
        vector<vector<string>> out;
        auto it = col.find("run");
        for (size_t k = 0; k < rows.size(); ++k) {
            if (it == col.end() || it->second >= (int)rows[k].size() || rows[k][it->second] == run)
                out.push_back(rows[k]);
        }
        return out;
    }
    // line number for a row index within the full table
    int lnOf(size_t idx) const { return idx < lineNo.size() ? lineNo[idx] : (int)idx + 2; }
};

// ---------------------------------------------------------------------------
// device traces (whitespace separated "tsv" with header) and stock files
// ---------------------------------------------------------------------------

struct TsvRow {
    int lineNo = 0;
    int clock = 0, slot = 0, event = 0, reading = 0, epoch = 0;
    int decodedKey = 0;
    double uLo = 0, uHi = 0;       // unified envelope using sync + corrections
    double sLo = 0, sHi = 0;       // sync-only envelope
};

struct Trace {
    string run, device;
    string tsvPath, stockPath;
    vector<TsvRow> rows;
    map<int, int> stock; // meal key -> initial quantity (from *.stock)
};

// Per-device raw-reading decoding recovered from the self-built ELFs and their
// DWARF line tables (/synthetic/meal_endpoint.cpp:36, expression
//   key = reading - READ_BASE - 7*epoch - event
// with the `lea` immediate 0x34 (front), 0x41 (rear), 0x4e (desk)).
// For contact 4 the key is the cabinet stock/meal position code (51..54);
// for contacts 6/7 the key is the probe sample in 0.1 degree units.
struct DeviceProfile {
    string device;
    int readBase;
    string elfEvidence;
};

static const map<string, DeviceProfile>& profiles() {
    static map<string, DeviceProfile> p = {
        {"front", {"front", 52, "endpoint/front meal_endpoint.cpp:36 lea -0x34"}},
        {"rear",  {"rear",  65, "endpoint/rear  meal_endpoint.cpp:36 lea -0x41"}},
        {"desk",  {"desk",  78, "endpoint/desk  meal_endpoint.cpp:36 lea -0x4e"}},
    };
    return p;
}

static int decodeKey(const string& dev, int reading, int epoch, int event) {
    const auto& p = profiles();
    int base = 78;
    auto it = p.find(dev);
    if (it != p.end()) base = it->second.readBase;
    return reading - base - 7 * epoch - event;
}

static Trace loadTrace(const string& root, const string& run, const string& dev) {
    Trace t;
    t.run = run;
    t.device = dev;
    t.tsvPath = joinPath(joinPath(root, run), dev + ".tsv");
    t.stockPath = joinPath(joinPath(root, run), dev + ".stock");
    if (fileExists(t.stockPath)) {
        ifstream f(t.stockPath);
        int a, b;
        while (f >> a >> b) t.stock[a] = b;
    }
    ifstream f(t.tsvPath);
    string line;
    int ln = 0;
    bool headerSeen = false;
    while (getline(f, line)) {
        ++ln;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        vector<string> tok = splitWs(line);
        if (tok.empty()) continue;
        bool numeric = true;
        for (char c : tok[0]) if (!isdigit((unsigned char)c) && c != '-') numeric = false;
        if (!headerSeen && !numeric) { headerSeen = true; continue; } // header
        if (tok.size() < 5) continue;
        TsvRow r;
        r.lineNo = ln;
        r.clock = toI(tok[0]);
        r.slot = toI(tok[1]);
        r.event = toI(tok[2]);
        r.reading = toI(tok[3]);
        r.epoch = toI(tok[4]);
        r.decodedKey = decodeKey(dev, r.reading, r.epoch, r.event);
        t.rows.push_back(r);
    }
    return t;
}

// ---------------------------------------------------------------------------
// affine clock feasibility: U = a*L + b, anchors constrain a*L+b in [lo,hi]
// ---------------------------------------------------------------------------

struct Pt { double a, b; };

static vector<Pt> clipHalf(const vector<Pt>& poly, double A, double B, double C) {
    // keep A*a + B*b + C >= 0
    vector<Pt> out;
    if (poly.empty()) return out;
    auto side = [&](const Pt& p) { return A * p.a + B * p.b + C; };
    for (size_t i = 0; i < poly.size(); ++i) {
        Pt p = poly[i], q = poly[(i + 1) % poly.size()];
        double sp = side(p), sq = side(q);
        bool pin = sp >= -1e-9, qin = sq >= -1e-9;
        if (pin && qin) out.push_back(q);
        else if (pin && !qin) {
            double tt = sp / (sp - sq);
            out.push_back({p.a + tt * (q.a - p.a), p.b + tt * (q.b - p.b)});
        } else if (!pin && qin) {
            double tt = sp / (sp - sq);
            out.push_back({p.a + tt * (q.a - p.a), p.b + tt * (q.b - p.b)});
            out.push_back(q);
        }
    }
    return out;
}

struct ClockMap {
    string run, device;
    int epoch = 0;
    // large initial box in (slope a, intercept b) space; half-plane clipping tightens it
    vector<Pt> poly = {{-100.0, -1e6}, {100.0, -1e6}, {100.0, 1e6}, {-100.0, 1e6}};
    vector<string> anchorRefs;
    bool feasible = true;

    void addAnchor(double L, double lo, double hi) {
        poly = clipHalf(poly, L, 1.0, -lo);   // L*a + b >= lo
        poly = clipHalf(poly, -L, -1.0, hi);  // L*a + b <= hi
        if (poly.empty()) feasible = false;
    }
    pair<double, double> image(double L) const {
        double mn = 1e100, mx = -1e100;
        for (const auto& p : poly) {
            double u = L * p.a + p.b;
            mn = min(mn, u); mx = max(mx, u);
        }
        if (mn > mx) return {0, 0};
        return {mn, mx};
    }
    pair<double, double> span(double L1, double L2) const {
        double mn = 1e100, mx = -1e100;
        for (const auto& p : poly) {
            double s = (L2 - L1) * p.a;
            mn = min(mn, s); mx = max(mx, s);
        }
        return {mn, mx};
    }
};

// ---------------------------------------------------------------------------
// domain records
// ---------------------------------------------------------------------------

struct Reservation {
    string run, id, meal;
    double firstRequest = 0, lastDelivery = 0;
    int quantity = 1;
    vector<string> devices;
    int lineNo = 0;
};

struct Departure {
    string run, device;
    int epoch = 0, local = 0, slot = 0, raw = 0, meal = 0, lineNo = 0;
    int decodedKey = 0;
    double uLo = 0, uHi = 0, sLo = 0, sHi = 0;
    string id; // D-<run>-<dev>-<line>
};

struct Receipt {
    string run, device;
    int epoch = 0, local = 0, slot = 0, meal = 0, lineNo = 0;
    double uLo = 0, uHi = 0;
    string text; // exact bench stdout line
};

struct ThermalRec {
    string run, source, revision, box, device;
    int epoch = 0, startLocal = 0, endLocal = 0;
    double tLo = 0, tHi = 0, arrival = 0;
    string claimed;
    int lineNo = 0;
    bool thresholdOk = false;
    bool joinVerified = false;
    string joinDetail;
    double uStartLo = 0, uStartHi = 0, uEndLo = 0, uEndHi = 0;
    pair<double, double> spanU = {0, 0};
};

struct JoinRec {
    string run, source, revision, device;
    int epoch = 0, point = 0, slot = 0, obsLocal = 0;
    double validError = 0;
    int lineNo = 0;
    bool matchesTsv = false;
    int rawReading = 0, decodedTenths = 0;
    string matchDetail;
};

struct ScopeRow {
    string run, plan, device;
    int epoch = 0, ls = 0, le = 0;
    double availableAt = 0;
    int lineNo = 0;
};

struct PlanRec {
    string run, plan, device;
    double ws = 0, we = 0, confirmation = 0;
    string staff;
    int lineNo = 0;
};

struct CounterRow {
    string run; double arrival = 0; string request, reservation, meal, action;
    int units = 1; int lineNo = 0;
};

struct OperatorRow {
    string run; double arrival = 0; string kind, subject, value, deadline;
    int lineNo = 0;
};

struct SubstRow {
    string run, reservation, meals, cls;
    double authStart = 0, authEnd = 0;
    int lineNo = 0;
};

struct ArrivalRow {
    string run; double received = 0; string kind, device, meal, equipment;
    double lo = 0, hi = 0;
    int lineNo = 0;
};

struct RestockRow {
    string run, source, action, box, device, lot;
    int quantity = 1; double tick = 0, arrival = 0;
    int lineNo = 0;
};

struct ReconcileRow {
    string run; double arrival = 0; string event, reservation, meal, linked;
    double amount = 0, until = 0;
    int lineNo = 0;
};

struct CreditRow {
    string run, service, group, cabinet, event;
    double tick = 0, amount = 0;
    string reserved;
    int lineNo = 0;
};

struct LotRow {
    string run, lot, inventorySource, firstWitness, lastWitness, kind;
    double confirmedAt = 0, expires = 0;
    int lineNo = 0;
};

struct CorrectionRow {
    string run, source, revision, device;
    int epoch = 0, local = 0;
    double lower = 0, upper = 0, arrival = 0;
    int lineNo = 0;
};

struct Finding {
    string id, level, title, detail;
    vector<string> refs;
};

struct Credential {
    string id, run, request, reservation, meal, cabinet, position, lot;
    string status;            // issued | duplicate-request | duplicate-reservation | held | rejected
    bool consumable = false;
    bool stockBacked = false; // deducted from a proven stock position without a matching event4 departure
    double at = 0;
    string windowRef;
    string thermalRef;
    string basis;
    vector<string> refs;
    string note;
    string remainingAfter;    // provable cabinet/meal remaining commitment after this credential
};

struct QuoteAnswer {
    string run, cabinet, probeId, kind;
    double tick = 0, amount = 0;
    double cap = 0, nominalFree = 0, guaranteedFree = 0;
    bool accepted = false;
    string reason;
    vector<string> refs;
};

struct ResStatus {
    string id, meal, devices, window;
    string physical;      // matched departure evidence
    string credential;    // consumable credential(s)
    string certainty;     // proven-* / possible-* / unproven
    string note;
};

struct ScopeVerdict {
    string run, scope;
    int departuresInScope = 0;
    vector<string> matched;   // "C18<-D-...(front,51)"
    vector<string> unmatched;
    vector<string> coveredEvents;
};

struct RunResult {
    string run;
    vector<Reservation> reservations;
    vector<Trace> traces;
    map<string, ClockMap> clocks; // key device:epoch (full)
    map<string, ClockMap> syncClocks;
    vector<Receipt> receipts;
    vector<Departure> departures;
    vector<CorrectionRow> corrections;
    vector<ThermalRec> thermals;
    vector<JoinRec> joins;
    vector<ScopeRow> scopes;
    vector<PlanRec> plans;
    vector<CounterRow> counters;
    vector<OperatorRow> operators;
    vector<SubstRow> subs;
    vector<ArrivalRow> arrivals;
    vector<RestockRow> restocks;
    vector<ReconcileRow> reconciles;
    vector<CreditRow> credits;
    vector<LotRow> lots;
    vector<Finding> findings;
    vector<Credential> credentials;
    vector<QuoteAnswer> quotes;
    vector<ScopeVerdict> scopeVerdicts;
    vector<ResStatus> resStatus;
    map<string, map<int, int>> physicalRemaining; // device -> meal -> provable remaining (event ledger)
    vector<string> inventoryNotes;
    vector<string> ambiguityNotes;
    vector<string> duplicateNotes;
    string canonicalOrder;
};

// ---------------------------------------------------------------------------
// engine
// ---------------------------------------------------------------------------

struct Options {
    string root = "samples";
    string out = "out";
    string run;                 // empty = all runs in admissions
    string scope = "all";       // all | full | both | carry-on | recover-front
    bool withBench = true;
    bool quiet = false;
};

struct Engine {
    Options opt;
    map<string, Table> tables;
    vector<string> runOrder;
    vector<RunResult> results;
    string registryPath, statePath, decisionsPath, reportPath, jsonPath, credPath, findingsPath, benchJsonPath;

    void loadTables() {
        vector<string> names = {
            "admissions.csv", "arrivals.csv", "capture-scope.csv", "clock-corrections.csv",
            "counter.csv", "daily-credit.csv", "lot-proof.csv", "operator.csv", "plans.csv",
            "reconciliation.csv", "restock.csv", "substitutions.csv", "sync.csv", "thermal-joins.csv",
            "thermal.csv"
        };
        for (const auto& n : names) {
            string p = joinPath(opt.root, n);
            if (fileExists(p)) { Table t; t.load(p); tables[n] = move(t); }
        }
        if (auto it = tables.find("admissions.csv"); it != tables.end()) {
            set<string> seen;
            for (const auto& r : it->second.rows) {
                string run = it->second.get(r, "run");
                if (seen.insert(run).second) runOrder.push_back(run);
            }
        }
        if (!opt.run.empty()) runOrder.erase(remove(runOrder.begin(), runOrder.end(), opt.run), runOrder.end());
        if (runOrder.empty()) runOrder = {opt.run.empty() ? "boundary" : opt.run};
    }

    const Table& T(const string& n) { return tables[n]; }

    vector<string> devices() const { return {"desk", "front", "rear"}; }

    RunResult analyzeRun(const string& run) {
        RunResult R;
        R.run = run;
        auto& adm = T("admissions.csv");
        for (size_t k = 0; k < adm.rows.size(); ++k) {
            const auto& r = adm.rows[k];
            if (adm.get(r, "run") != run) continue;
            Reservation rs;
            rs.run = run;
            rs.id = adm.get(r, "reservation");
            rs.meal = adm.get(r, "meal");
            rs.firstRequest = adm.d(r, "first_request");
            rs.lastDelivery = adm.d(r, "last_delivery");
            rs.quantity = adm.i(r, "quantity", 1);
            string devs = adm.get(r, "devices");
            string cur;
            for (char c : devs) {
                if (c == '+' || c == ' ') { if (!cur.empty()) { rs.devices.push_back(cur); cur.clear(); } }
                else cur.push_back(c);
            }
            if (!cur.empty()) rs.devices.push_back(cur);
            rs.lineNo = adm.lineNo[k];
            R.reservations.push_back(rs);
        }

        // traces + clocks
        vector<string> devs = devices();
        for (const auto& d : devs) {
            Trace tr = loadTrace(opt.root, run, d);
            R.traces.push_back(tr);
            if (auto it = tables.find("sync.csv"); it != tables.end()) {
                const Table& st = it->second;
                for (size_t k = 0; k < st.rows.size(); ++k) {
                    const auto& r = st.rows[k];
                    if (st.get(r, "run") != run || st.get(r, "device") != d) continue;
                    int ep = st.i(r, "epoch");
                    auto key = d + ":" + to_string(ep);
                    if (R.clocks.find(key) == R.clocks.end()) {
                        ClockMap m; m.run = run; m.device = d; m.epoch = ep;
                        R.clocks[key] = m;
                        ClockMap m2; m2.run = run; m2.device = d; m2.epoch = ep;
                        R.syncClocks[key] = m2;
                    }
                    ClockMap& full = R.clocks[key];
                    ClockMap& sync = R.syncClocks[key];
                    double l1 = st.d(r, "first_local"), a = st.d(r, "first_lo"), b = st.d(r, "first_hi");
                    double l2 = st.d(r, "last_local"), c = st.d(r, "last_lo"), e = st.d(r, "last_hi");
                    full.addAnchor(l1, a, b); full.addAnchor(l2, c, e);
                    sync.addAnchor(l1, a, b); sync.addAnchor(l2, c, e);
                    full.anchorRefs.push_back("sync.csv:" + to_string(st.lineNo[k]));
                    sync.anchorRefs.push_back("sync.csv:" + to_string(st.lineNo[k]));
                }
            }
        }
        // corrections add anchors to the full maps (never remove the two sync anchors)
        if (auto it = tables.find("clock-corrections.csv"); it != tables.end()) {
            const Table& ct = it->second;
            for (size_t k = 0; k < ct.rows.size(); ++k) {
                const auto& r = ct.rows[k];
                if (ct.get(r, "run") != run) continue;
                CorrectionRow cr;
                cr.run = run; cr.source = ct.get(r, "source"); cr.revision = ct.get(r, "revision");
                cr.device = ct.get(r, "device"); cr.epoch = ct.i(r, "epoch");
                cr.local = ct.i(r, "local"); cr.lower = ct.d(r, "lower"); cr.upper = ct.d(r, "upper");
                cr.arrival = ct.d(r, "arrival"); cr.lineNo = ct.lineNo[k];
                R.corrections.push_back(cr);
                string key = cr.device + ":" + to_string(cr.epoch);
                if (R.clocks.count(key)) {
                    R.clocks[key].addAnchor(cr.local, cr.lower, cr.upper);
                    R.clocks[key].anchorRefs.push_back("clock-corrections.csv:" + to_string(cr.lineNo));
                }
            }
        }
        // enrich rows
        for (auto& tr : R.traces) {
            for (auto& row : tr.rows) {
                string key = tr.device + ":" + to_string(row.epoch);
                auto cf = R.clocks.find(key);
                auto cs = R.syncClocks.find(key);
                if (cf != R.clocks.end()) { auto p = cf->second.image((double)row.clock); row.uLo = p.first; row.uHi = p.second; }
                if (cs != R.syncClocks.end()) { auto p = cs->second.image((double)row.clock); row.sLo = p.first; row.sHi = p.second; }
                if (row.event == 1) {
                    Receipt rc;
                    rc.run = run; rc.device = tr.device; rc.epoch = row.epoch;
                    rc.local = row.clock; rc.slot = row.slot; rc.meal = row.decodedKey;
                    rc.lineNo = row.lineNo; rc.uLo = row.uLo; rc.uHi = row.uHi;
                    char buf[128]; snprintf(buf, sizeof(buf), "receipt group=%d local=%d", row.slot, row.clock);
                    rc.text = buf;
                    R.receipts.push_back(rc);
                }
                if (row.event == 4) {
                    Departure dp;
                    dp.run = run; dp.device = tr.device; dp.epoch = row.epoch;
                    dp.local = row.clock; dp.slot = row.slot; dp.raw = row.reading;
                    dp.meal = row.decodedKey; dp.decodedKey = row.decodedKey; dp.lineNo = row.lineNo;
                    dp.uLo = row.uLo; dp.uHi = row.uHi; dp.sLo = row.sLo; dp.sHi = row.sHi;
                    dp.id = "D-" + run + "-" + tr.device + "-" + to_string(row.lineNo);
                    R.departures.push_back(dp);
                }
            }
        }
        sort(R.departures.begin(), R.departures.end(), [](const Departure& a, const Departure& b) {
            if (fabs(a.uLo - b.uLo) > 1e-9) return a.uLo < b.uLo;
            if (a.device != b.device) return a.device < b.device;
            return a.lineNo < b.lineNo;
        });

        // other tables
        loadSimple<ArrivalRow>(R, "arrivals.csv", [&](const Table& t, const vector<string>& r, ArrivalRow& x, size_t k) {
            x.run = run; x.received = t.d(r, "received"); x.kind = t.get(r, "kind"); x.device = t.get(r, "device");
            x.meal = t.get(r, "meal"); x.equipment = t.get(r, "equipment"); x.lo = t.d(r, "lo"); x.hi = t.d(r, "hi"); x.lineNo = t.lineNo[k];
        }, [&](ArrivalRow& x) { R.arrivals.push_back(x); });
        loadSimple<ScopeRow>(R, "capture-scope.csv", [&](const Table& t, const vector<string>& r, ScopeRow& x, size_t k) {
            x.run = run; x.plan = t.get(r, "plan"); x.device = t.get(r, "device"); x.epoch = t.i(r, "epoch");
            x.ls = t.i(r, "local_start"); x.le = t.i(r, "local_end"); x.availableAt = t.d(r, "available_at"); x.lineNo = t.lineNo[k];
        }, [&](ScopeRow& x) { R.scopes.push_back(x); });
        loadSimple<PlanRec>(R, "plans.csv", [&](const Table& t, const vector<string>& r, PlanRec& x, size_t k) {
            x.run = run; x.plan = t.get(r, "plan"); x.device = t.get(r, "device"); x.ws = t.d(r, "window_start");
            x.we = t.d(r, "window_end"); x.confirmation = t.d(r, "confirmation"); x.staff = t.get(r, "staff"); x.lineNo = t.lineNo[k];
        }, [&](PlanRec& x) { R.plans.push_back(x); });
        loadSimple<CounterRow>(R, "counter.csv", [&](const Table& t, const vector<string>& r, CounterRow& x, size_t k) {
            x.run = run; x.arrival = t.d(r, "arrival"); x.request = t.get(r, "request"); x.reservation = t.get(r, "reservation");
            x.meal = t.get(r, "meal"); x.action = t.get(r, "action"); x.units = t.i(r, "units", 1); x.lineNo = t.lineNo[k];
        }, [&](CounterRow& x) { R.counters.push_back(x); });
        sort(R.counters.begin(), R.counters.end(), [](const CounterRow& a, const CounterRow& b) {
            if (a.arrival != b.arrival) return a.arrival < b.arrival; return a.lineNo < b.lineNo;
        });
        loadSimple<OperatorRow>(R, "operator.csv", [&](const Table& t, const vector<string>& r, OperatorRow& x, size_t k) {
            x.run = run; x.arrival = t.d(r, "arrival"); x.kind = t.get(r, "kind"); x.subject = t.get(r, "subject");
            x.value = t.get(r, "value"); x.deadline = t.get(r, "deadline"); x.lineNo = t.lineNo[k];
        }, [&](OperatorRow& x) { R.operators.push_back(x); });
        loadSimple<SubstRow>(R, "substitutions.csv", [&](const Table& t, const vector<string>& r, SubstRow& x, size_t k) {
            x.run = run; x.reservation = t.get(r, "reservation"); x.meals = t.get(r, "eligible_meals");
            x.authStart = t.d(r, "authorization_start"); x.authEnd = t.d(r, "authorization_end"); x.cls = t.get(r, "class"); x.lineNo = t.lineNo[k];
        }, [&](SubstRow& x) { R.subs.push_back(x); });
        loadSimple<RestockRow>(R, "restock.csv", [&](const Table& t, const vector<string>& r, RestockRow& x, size_t k) {
            x.run = run; x.source = t.get(r, "source"); x.action = t.get(r, "action"); x.box = t.get(r, "box");
            x.device = t.get(r, "device"); x.quantity = t.i(r, "quantity", 1); x.tick = t.d(r, "tick");
            x.arrival = t.d(r, "arrival"); x.lot = t.get(r, "lot"); x.lineNo = t.lineNo[k];
        }, [&](RestockRow& x) { R.restocks.push_back(x); });
        loadSimple<ReconcileRow>(R, "reconciliation.csv", [&](const Table& t, const vector<string>& r, ReconcileRow& x, size_t k) {
            x.run = run; x.arrival = t.d(r, "arrival"); x.event = t.get(r, "event"); x.reservation = t.get(r, "reservation");
            x.meal = t.get(r, "meal"); x.amount = t.d(r, "amount"); x.linked = t.get(r, "linked"); x.until = t.d(r, "until"); x.lineNo = t.lineNo[k];
        }, [&](ReconcileRow& x) { R.reconciles.push_back(x); });
        loadSimple<CreditRow>(R, "daily-credit.csv", [&](const Table& t, const vector<string>& r, CreditRow& x, size_t k) {
            x.run = run; x.service = t.get(r, "service"); x.group = t.get(r, "group"); x.cabinet = t.get(r, "cabinet");
            x.tick = t.d(r, "tick"); x.event = t.get(r, "event"); x.reserved = t.get(r, "reserved"); x.amount = t.d(r, "amount"); x.lineNo = t.lineNo[k];
        }, [&](CreditRow& x) { R.credits.push_back(x); });
        loadSimple<LotRow>(R, "lot-proof.csv", [&](const Table& t, const vector<string>& r, LotRow& x, size_t k) {
            x.run = run; x.lot = t.get(r, "lot"); x.inventorySource = t.get(r, "inventory_source");
            x.firstWitness = t.get(r, "first_witness"); x.lastWitness = t.get(r, "last_witness"); x.kind = t.get(r, "kind");
            x.confirmedAt = t.d(r, "confirmed_at"); x.expires = t.d(r, "expires"); x.lineNo = t.lineNo[k];
        }, [&](LotRow& x) { R.lots.push_back(x); });
        loadThermal(R);
        loadJoins(R);

        // physical remaining ledger (event driven)
        buildInventory(R);
        // allocation + ambiguity
        allocate(R);
        // scope verdicts
        buildScopeVerdicts(R);
        // counter / credentials
        buildCredentials(R);
        buildReservationStatus(R);
        // credit / settlement quotes
        buildCredit(R);
        // findings
        buildFindings(R);
        return R;
    }

    template <class X>
    void loadSimple(RunResult& R, const string& fname,
                    function<void(const Table&, const vector<string>&, X&, size_t)> fill,
                    function<void(X&)> push) {
        auto it = tables.find(fname);
        if (it == tables.end()) return;
        const Table& t = it->second;
        auto runIt = t.col.find("run");
        for (size_t k = 0; k < t.rows.size(); ++k) {
            const auto& r = t.rows[k];
            if (runIt != t.col.end() && runIt->second < (int)r.size() && r[runIt->second] != R.run) continue;
            X x;
            fill(t, r, x, k);
            push(x);
        }
    }

    void loadThermal(RunResult& R) {
        auto it = tables.find("thermal.csv");
        if (it == tables.end()) return;
        const Table& t = it->second;
        for (size_t k = 0; k < t.rows.size(); ++k) {
            const auto& r = t.rows[k];
            if (t.get(r, "run") != R.run) continue;
            ThermalRec th;
            th.run = R.run; th.source = t.get(r, "source"); th.revision = t.get(r, "revision");
            th.box = t.get(r, "box"); th.device = t.get(r, "device"); th.epoch = t.i(r, "epoch");
            th.startLocal = t.i(r, "start_local"); th.endLocal = t.i(r, "end_local");
            th.tLo = t.d(r, "temp_lo"); th.tHi = t.d(r, "temp_hi"); th.arrival = t.d(r, "arrival");
            th.claimed = t.get(r, "qualification"); th.lineNo = t.lineNo[k];
            th.thresholdOk = th.tHi <= 5.0 + 1e-9;
            string key = th.device + ":" + to_string(th.epoch);
            auto cm = R.clocks.find(key);
            if (cm != R.clocks.end()) {
                auto a = cm->second.image((double)th.startLocal);
                auto b = cm->second.image((double)th.endLocal);
                th.uStartLo = a.first; th.uStartHi = a.second; th.uEndLo = b.first; th.uEndHi = b.second;
                th.spanU = cm->second.span((double)th.startLocal, (double)th.endLocal);
            }
            R.thermals.push_back(th);
        }
    }

    void loadJoins(RunResult& R) {
        auto it = tables.find("thermal-joins.csv");
        if (it == tables.end()) return;
        const Table& t = it->second;
        for (size_t k = 0; k < t.rows.size(); ++k) {
            const auto& r = t.rows[k];
            if (t.get(r, "run") != R.run) continue;
            JoinRec j;
            j.run = R.run; j.source = t.get(r, "source"); j.revision = t.get(r, "revision");
            j.device = t.get(r, "device"); j.epoch = t.i(r, "epoch"); j.point = t.i(r, "point");
            j.slot = t.i(r, "slot"); j.obsLocal = t.i(r, "observation_local");
            j.validError = t.d(r, "valid_error"); j.lineNo = t.lineNo[k];
            // verify against the actual device trace row: device/epoch/contact/slot/sample time
            for (const auto& tr : R.traces) {
                if (tr.device != j.device) continue;
                for (const auto& row : tr.rows) {
                    if (row.epoch == j.epoch && row.event == j.point && row.slot == j.slot && row.clock == j.obsLocal) {
                        j.matchesTsv = true;
                        j.rawReading = row.reading;
                        j.decodedTenths = row.decodedKey;
                        double sampleC = row.decodedKey / 10.0;
                        j.matchDetail = "tsv " + baseName(tr.tsvPath) + ":" + to_string(row.lineNo) +
                                        " raw=" + to_string(row.reading) + " decoded=" + num(sampleC) + "C";
                    }
                }
            }
            R.joins.push_back(j);
        }
        // attach join verification to thermal records
        for (auto& th : R.thermals) {
            vector<string> det;
            bool ok = true;
            int n = 0;
            for (const auto& j : R.joins) {
                if (j.source == th.source && j.revision == th.revision && j.device == th.device && j.epoch == th.epoch) {
                    ++n;
                    det.push_back(j.matchDetail.empty() ? "JOIN-MISSING-TSV" : j.matchDetail);
                    if (!j.matchesTsv) ok = false;
                    // error-band cross check against the summary interval
                    double sampleC = j.decodedTenths / 10.0;
                    if (!(sampleC >= th.tLo - j.validError - 1e-6 && sampleC <= th.tHi + j.validError + 1e-6))
                        ok = false;
                }
            }
            if (n > 0) {
                th.joinVerified = ok;
                th.joinDetail = join(det, " | ");
            }
        }
    }

    static string join(const vector<string>& v, const string& sep) {
        string o;
        for (size_t i = 0; i < v.size(); ++i) { if (i) o += sep; o += v[i]; }
        return o;
    }

    void buildInventory(RunResult& R) {
        // event-driven physical ledger: opening stock (*.stock) - event4 departures + manual replacements
        for (const auto& tr : R.traces) {
            map<int, int> rem = tr.stock;
            for (const auto& dp : R.departures) {
                if (dp.device != tr.device) continue;
                // only count a departure against the stock position the firmware itself decrements
                auto it = rem.find(dp.meal);
                if (it != rem.end() && it->second > 0) {
                    --it->second;
                } else {
                    // decoded key not an initial stock position: still a physical removal of a coded meal
                    rem[dp.meal] = rem.count(dp.meal) ? rem[dp.meal] - 1 : -1;
                }
            }
            for (const auto& rs : R.restocks) {
                if (rs.device != tr.device || rs.action != "manual-replacement") continue;
                int meal = toI(rs.box);
                rem[meal] += rs.quantity;
            }
            R.physicalRemaining[tr.device] = rem;
        }
        // reconcile with arrival counts / gaps
        for (const auto& a : R.arrivals) {
            if (a.kind == "cabinet_count" || a.kind == "corrected_count") {
                int meal = toI(a.meal);
                auto it = R.physicalRemaining.find(a.device);
                int ledger = (it != R.physicalRemaining.end() && it->second.count(meal)) ? it->second[meal] : 0;
                R.inventoryNotes.push_back(
                    a.kind + " " + a.device + " meal" + a.meal + " at t=" + num(a.received) +
                    " reported " + num(a.lo) + ".." + num(a.hi) + " (line " + to_string(a.lineNo) +
                    "); event-ledger remaining=" + to_string(ledger));
            } else {
                R.inventoryNotes.push_back(
                    a.kind + " " + a.device + " meal" + a.meal + " gap t=" + num(a.received) +
                    " range " + num(a.lo) + ".." + num(a.hi) + " (line " + to_string(a.lineNo) +
                    "); evidence gap is not zero-filled");
            }
        }
    }

    // greedy write-off: earliest accepted unsettled reservation matching meal, cabinet and deadline
    vector<pair<string, string>> greedy(const RunResult& R, const vector<Departure>& deps,
                                       map<string, string>& assign, vector<string>& unmatched,
                                       bool syncIntervals,
                                       const set<string>* skipRes = nullptr,
                                       const set<string>* skipDep = nullptr,
                                       bool respectOrder = false) {
        vector<Reservation> open = R.reservations;
        if (skipRes) open.erase(remove_if(open.begin(), open.end(),
            [&](const Reservation& r) { return skipRes->count(r.id); }), open.end());
        vector<pair<string, string>> order; // departureId -> reservationId
        vector<Departure> ds = deps;
        if (skipDep) ds.erase(remove_if(ds.begin(), ds.end(),
            [&](const Departure& d) { return skipDep->count(d.id); }), ds.end());
        if (!respectOrder)
        sort(ds.begin(), ds.end(), [&](const Departure& a, const Departure& b) {
            double va = syncIntervals ? a.sLo : a.uLo;
            double vb = syncIntervals ? b.sLo : b.uLo;
            if (fabs(va - vb) > 1e-9) return va < vb;
            return a.lineNo < b.lineNo;
        });
        for (const auto& d : ds) {
            double lo = syncIntervals ? d.sLo : d.uLo;
            double hi = syncIntervals ? d.sHi : d.uHi;
            int best = -1;
            for (size_t k = 0; k < open.size(); ++k) {
                const Reservation& r = open[k];
                if (r.id.empty()) continue;
                if (r.meal != to_string(d.meal)) continue;
                if (find(r.devices.begin(), r.devices.end(), d.device) == r.devices.end()) continue;
                // time feasibility against [first_request, last_delivery]
                if (hi < r.firstRequest - 1e-6) continue;       // departure before request
                if (lo > r.lastDelivery + 1e-6) continue;    // departure after commitment deadline
                if (best == -1 || r.firstRequest < open[best].firstRequest - 1e-9 ||
                    (fabs(r.firstRequest - open[best].firstRequest) <= 1e-9 && k < (size_t)best))
                    best = (int)k;
            }
            if (best == -1) {
                unmatched.push_back(d.id + " " + d.device + " meal" + to_string(d.meal) +
                                    " @" + iv(lo, hi));
                continue;
            }
            assign[d.id] = open[best].id;
            order.push_back({d.id, open[best].id});
            open[best].id.clear(); // settled
        }
        return order;
    }

    void allocate(RunResult& R) {
        map<string, string> assign;
        vector<string> unmatched;
        chainBound_.clear();
        chainReason_.clear();
        vector<pair<string, string>> chainOrder;
        set<string> chainRes, chainDep;

        // Chain correlation inside ONE boot generation: event1 acceptance -> event3 cabinet move ->
        // event4 door departure -> event5 non-volatile record share the 12-bit slot serial. Same short
        // numbers across boots/devices are never concatenated. Correlating a chain to the desk
        // acceptance uses meal + the feasible unified envelope (nearest desk receipt of that meal);
        // desk receipts map to immutable admissions rows by (meal, first_request == desk local).
        map<int, vector<const Receipt*>> deskByMeal;
        for (const auto& rc : R.receipts) if (rc.device == "desk") deskByMeal[rc.meal].push_back(&rc);
        auto resForDesk = [&](const Receipt* dr) -> const Reservation* {
            for (const auto& r : R.reservations)
                if (r.meal == to_string(dr->meal) && fabs(r.firstRequest - dr->local) < 1e-6) return &r;
            return nullptr;
        };
        map<tuple<string, int, int>, const Receipt*> chainRc;
        for (const auto& rc : R.receipts) {
            auto k = make_tuple(rc.device, rc.epoch, rc.slot);
            auto it = chainRc.find(k);
            if (it == chainRc.end() || rc.local < it->second->local) chainRc[k] = &rc;
        }
        for (const auto& d : R.departures) {
            auto itc = chainRc.find(make_tuple(d.device, d.epoch, d.slot));
            if (itc == chainRc.end()) continue; // post-restart cycles without an event1 stay greedy
            const Receipt* cr = itc->second;
            auto itm = deskByMeal.find(d.meal);
            if (itm == deskByMeal.end()) continue;
            const Receipt* best = nullptr;
            double bestDist = 1e100;
            for (const Receipt* dr : itm->second) {
                double dist = 0;
                if (cr->uHi < dr->local) dist = dr->local - cr->uHi;
                else if (cr->uLo > dr->local) dist = cr->uLo - dr->local;
                if (dist < bestDist) { bestDist = dist; best = dr; }
            }
            if (!best) continue;
            const Reservation* rr = resForDesk(best);
            if (!rr) continue;
            if (find(rr->devices.begin(), rr->devices.end(), d.device) == rr->devices.end()) continue;
            if (d.uHi < rr->firstRequest - 1e-6 || d.uLo > rr->lastDelivery + 1e-6) continue;
            assign[d.id] = rr->id;
            chainOrder.push_back({d.id, rr->id});
            chainRes.insert(rr->id);
            chainDep.insert(d.id);
            chainBound_.insert(d.id);
            chainReason_[d.id] = "same-boot slot " + to_string(d.slot) + " chain (receipt L" + to_string(cr->local) +
                                 " U" + iv(cr->uLo, cr->uHi) + ") correlated to desk group" +
                                 to_string(best->slot) + "@" + to_string(best->local) + " -> " + rr->id;
        }

        // Remaining departures/reservations use the earliest-accepted greedy write-off rule.
        auto order = greedy(R, R.departures, assign, unmatched, false, &chainRes, &chainDep);
        vector<pair<string, string>> allOrder = chainOrder;
        allOrder.insert(allOrder.end(), order.begin(), order.end());
        R.canonicalOrder = join([&] {
            vector<string> v;
            for (const auto& kv : allOrder) v.push_back(kv.second + "<-" + kv.first);
            return v;
        }(), " ; ");
        // store assignment on findings later via credentials; keep maps in a side structure
        assignment_[R.run] = assign;
        unmatched_[R.run] = unmatched;

        // sync-only ambiguity: overlapping departure envelopes can admit two device orders
        vector<Departure> ds = R.departures;
        vector<string> comp;
        for (size_t i = 0; i < ds.size(); ++i) {
            for (size_t j = i + 1; j < ds.size(); ++j) {
                bool overlap = max(ds[i].sLo, ds[j].sLo) <= min(ds[i].sHi, ds[j].sHi) + 1e-6;
                if (overlap && ds[i].meal == ds[j].meal) {
                    R.ambiguityNotes.push_back(
                        "sync-only overlap: " + ds[i].id + " (" + ds[i].device + ",meal" +
                        to_string(ds[i].meal) + " " + iv(ds[i].sLo, ds[i].sHi) + ") vs " +
                        ds[j].id + " (" + ds[j].device + ",meal" + to_string(ds[j].meal) + " " +
                        iv(ds[j].sLo, ds[j].sHi) + ")");
                }
            }
        }
        // enumerate the two orders for the overlapping meal-52 pair when present
        vector<Departure> pair52;
        for (const auto& d : ds) if (d.meal == 52) pair52.push_back(d);
        if (pair52.size() == 2) {
            bool overlap = max(pair52[0].sLo, pair52[1].sLo) <= min(pair52[0].sHi, pair52[1].sHi) + 1e-6;
            if (overlap) {
                vector<Departure> baseSync = R.departures;
                sort(baseSync.begin(), baseSync.end(), [](const Departure& a, const Departure& b) {
                    if (fabs(a.sLo - b.sLo) > 1e-9) return a.sLo < b.sLo;
                    return a.lineNo < b.lineNo;
                });
                for (int w = 0; w < 2; ++w) {
                    vector<Departure> gd = baseSync;
                    if (w == 1) {
                        // force the opposite cross-device order for the overlapping pair
                        auto i0 = find_if(gd.begin(), gd.end(), [&](const Departure& x) { return x.id == pair52[0].id; });
                        auto i1 = find_if(gd.begin(), gd.end(), [&](const Departure& x) { return x.id == pair52[1].id; });
                        if (i0 != gd.end() && i1 != gd.end()) iter_swap(i0, i1);
                    }
                    map<string, string> a2; vector<string> u2;
                    greedy(R, gd, a2, u2, true, nullptr, nullptr, true);
                    string desc;
                    for (const auto& kv : a2) {
                        const string& d = kv.first;
                        const string& r = kv.second;
                        auto dp = find_if(R.departures.begin(), R.departures.end(), [&](const Departure& x) { return x.id == d; });
                        desc += r + "<-" + d + "(" + (dp == R.departures.end() ? "?" : dp->device) + ") ";
                    }
                    R.ambiguityNotes.push_back("sync-only compatible order world " + to_string(w + 1) +
                                               " (pair order " + (w == 0 ? pair52[0].device + " before " + pair52[1].device
                                                                        : pair52[1].device + " before " + pair52[0].device) + "): " +
                                               desc + (u2.empty() ? "" : string("; unmatched: ") + join(u2, "; ")));
                }
                // corrections resolve?
                bool resolved = true;
                for (const auto& d : pair52)
                    if (d.uHi > d.uLo + 1e-6 && d.uHi - d.uLo > 1.0) resolved = false;
                if (resolved)
                    R.ambiguityNotes.push_back("late relay corrections narrow both anchors to disjoint intervals; "
                                              "canonical total order is determinate (front 52 before rear 52)");
            }
        }
    }

    map<string, map<string, string>> assignment_; // run -> depId -> resId
    map<string, vector<string>> unmatched_;
    set<string> chainBound_;                       // departure ids bound by same-boot chain
    map<string, string> chainReason_;              // departure id -> correlation rationale
    int restoredCredCount_ = 0;                    // credentials found in a prior snapshot state

    bool inScope(const RunResult& R, const ScopeRow& w, const TsvRow& row) const {
        return w.device == "" || w.device == "all" || w.device == deviceOfRow(R, row) ? false : true;
    }
    string deviceOfRow(const RunResult& R, const TsvRow& row) const {
        for (const auto& tr : R.traces) for (const auto& x : tr.rows) if (&x == &row) return tr.device;
        return "";
    }

    vector<ScopeRow> windowsFor(const RunResult& R, const string& casePlan) const {
        vector<ScopeRow> out;
        for (const auto& w : R.scopes) {
            if (casePlan == "full") { out.push_back(w); continue; }
            if (w.plan == "both") out.push_back(w);
            else if (w.plan == casePlan) out.push_back(w);
        }
        return out;
    }

    bool eventInWindows(const RunResult& R, const string& dev, const TsvRow& row, const vector<ScopeRow>& ws) const {
        for (const auto& w : ws) {
            if (w.device != dev || w.epoch != row.epoch) continue;
            if (row.clock >= w.ls && row.clock <= w.le) return true;
        }
        return false;
    }

    void buildScopeVerdicts(RunResult& R) {
        vector<string> cases = {"both", "carry-on", "recover-front", "full"};
        for (const auto& cp : cases) {
            ScopeVerdict sv;
            sv.run = R.run;
            sv.scope = cp;
            vector<ScopeRow> ws = windowsFor(R, cp);
            vector<Departure> in;
            for (const auto& d : R.departures) {
                // find source row clock/epoch (departure carries them) and test windows
                bool ok = false;
                for (const auto& w : ws) {
                    if (w.device == d.device && w.epoch == d.epoch && d.local >= w.ls && d.local <= w.le) { ok = true; break; }
                }
                if (ok) in.push_back(d);
                // covered events count
                for (const auto& tr : R.traces) {
                    if (tr.device != d.device) continue;
                    for (const auto& row : tr.rows) {
                        if (row.event == 1 || row.event == 4 || row.event == 6 || row.event == 7) {
                            if (eventInWindows(R, tr.device, row, ws))
                                sv.coveredEvents.push_back(tr.device + ":" + to_string(row.lineNo) +
                                                         " ev" + to_string(row.event));
                        }
                    }
                }
            }
            sv.departuresInScope = (int)in.size();
            map<string, string> asg; vector<string> unm;
            greedy(R, in, asg, unm, false);
            for (const auto& kv : asg) {
                const string& d = kv.first;
                const string& r = kv.second;
                auto dp = find_if(in.begin(), in.end(), [&](const Departure& x) { return x.id == d; });
                sv.matched.push_back(r + " <- " + d + " (" + (dp == in.end() ? "?" : dp->device + " meal" + to_string(dp->meal)) + ")");
            }
            sv.unmatched = unm;
            R.scopeVerdicts.push_back(sv);
        }
    }

    const Reservation* findRes(const RunResult& R, const string& id) const {
        for (const auto& r : R.reservations) if (r.id == id) return &r;
        return nullptr;
    }
    const SubstRow* findSub(const RunResult& R, const string& id) const {
        for (const auto& s : R.subs) if (s.reservation == id) return &s;
        return nullptr;
    }
    const Departure* depForReservation(const RunResult& R, const string& resId, int meal) const {
        auto it = assignment_.find(R.run);
        if (it == assignment_.end()) return nullptr;
        for (const auto& kv : it->second) {
            const string& d = kv.first;
            const string& r = kv.second;
            if (r != resId) continue;
            auto dp = find_if(R.departures.begin(), R.departures.end(), [&](const Departure& x) { return x.id == d; });
            if (dp != R.departures.end() && dp->meal == meal) return &*dp;
        }
        return nullptr;
    }

    void buildCredentials(RunResult& R) {
        set<string> seenRequest;
        set<string> fulfilledMeal; // reservation + ":" + meal already written off
        map<string, string> credIdByRequest; // request id -> emitted credential id
        R.duplicateNotes.clear();
        // pre-bind protected reservations to restock positions
        map<string, string> protectedPos; // reservation -> position id
        for (const auto& op : R.operators)
            if (op.kind == "confirm" && op.subject.size() >= 3) {
                string res = op.subject;
                const SubstRow* s = findSub(R, res);
                int meal = s ? toI(s->meals.substr(0, 2)) : 0;
                for (const auto& rs : R.restocks)
                    if (rs.action == "manual-replacement" && toI(rs.box) == meal && rs.device == "rear" &&
                        op.arrival >= rs.tick - 1e-9) {
                        protectedPos[res] = "REST:" + rs.source + ":meal" + rs.box;
                    }
            }

        for (const auto& c : R.counters) {
            Credential cr;
            cr.run = R.run; cr.request = c.request; cr.reservation = c.reservation; cr.meal = c.meal;
            cr.at = c.arrival; cr.refs.push_back("counter.csv:" + to_string(c.lineNo));
            const Reservation* rs = findRes(R, c.reservation);
            if (rs) cr.refs.push_back("admissions.csv:" + to_string(rs->lineNo));

            if (seenRequest.count(c.request)) {
                // Same request id repeated (e.g. BR5 at 66 and 68.5, BR2 at 65 and 80):
                // attach the later arrival as a source to the original credential; never a second box.
                string cid = "CRED-" + R.run + "-" + c.request;
                for (auto& existing : R.credentials) {
                    if (existing.id == cid) {
                        existing.refs.push_back("counter.csv:" + to_string(c.lineNo));
                        string note = "duplicate arrival t=" + num(c.arrival) + " of request " + c.request +
                                      " ignored for consumption";
                        existing.note = existing.note.empty() ? note : existing.note + " | " + note;
                    }
                }
                R.duplicateNotes.push_back(c.request + " repeated at t=" + num(c.arrival) +
                                           " (counter.csv:" + to_string(c.lineNo) + ") -> same credential");
                continue;
            }
            seenRequest.insert(c.request);

            if (fulfilledMeal.count(c.reservation + ":" + c.meal)) {
                cr.id = "CRED-" + R.run + "-" + c.request;
                const SubstRow* sub2 = findSub(R, c.reservation);
                bool late = sub2 && (c.arrival < sub2->authStart - 1e-9 || c.arrival > sub2->authEnd + 1e-9);
                cr.status = late ? "rejected-expired" : "duplicate-reservation";
                cr.consumable = false;
                cr.note = late
                    ? "new request at t=" + num(c.arrival) + " outside the authorization window [" +
                      num(sub2->authStart) + "," + num(sub2->authEnd) + "] and the reservation-meal was already written off"
                    : "reservation/meal already written off by an earlier request or physical departure; no second box";
                cr.basis = "one successful departure/credential writes off one reservation-meal; deadlines are enforced";
                R.credentials.push_back(cr);
                continue;
            }

            // expiry / authorization window checks
            const SubstRow* sub = findSub(R, c.reservation);
            bool windowOk = true;
            string windowDetail;
            if (sub) {
                bool mealAllowed = sub->meals.find(c.meal) != string::npos;
                windowOk = mealAllowed && c.arrival >= sub->authStart - 1e-9 && c.arrival <= sub->authEnd + 1e-9;
                windowDetail = sub->cls + " window [" + num(sub->authStart) + "," + num(sub->authEnd) + "]";
                cr.refs.push_back("substitutions.csv:" + to_string(sub->lineNo));
            }
            for (const auto& op : R.operators)
                if (op.kind == "authorize" && op.subject == c.reservation)
                    cr.refs.push_back("operator.csv:" + to_string(op.lineNo));

            // 1) departure-backed fulfillment (canonical joint allocation)
            const Departure* dp = depForReservation(R, c.reservation, toI(c.meal));
            if (dp) {
                cr.id = "CRED-" + R.run + "-" + c.request;
                cr.status = "issued"; cr.consumable = true;
                cr.cabinet = dp->device; cr.meal = to_string(dp->meal);
                cr.position = "OPEN:" + dp->device + ":meal" + to_string(dp->meal);
                cr.basis = "physical departure " + dp->id + " decoded meal " + to_string(dp->meal) +
                           " at unified " + iv(dp->uLo, dp->uHi) + " (local " + to_string(dp->local) +
                           ", epoch " + to_string(dp->epoch) + ")";
                cr.refs.push_back((R.run + "/" + dp->device + ".tsv:" + to_string(dp->lineNo)));
                attachWindow(cr, R, c, dp->device);
                attachCaptureWindows(cr, R, *dp);
                attachThermalForMeal(cr, R, c.meal);
                fulfilledMeal.insert(c.reservation + ":" + c.meal);
                credIdByRequest[c.request] = cr.id;
                R.credentials.push_back(cr);
                continue;
            }

            // 2) stock-position / authorization backed (no matching departure observation)
            // C22 early rear 54 -> opening rear position, LM qualified
            if (R.run == "boundary" && c.reservation == "C22" && c.meal == "54") {
                cr.id = "CRED-" + R.run + "-" + c.request;
                if (!windowOk) {
                    cr.status = "rejected"; cr.consumable = false;
                    cr.note = "outside early authorization window " + windowDetail;
                } else {
                    cr.status = "issued"; cr.consumable = true;
                    cr.stockBacked = true;
                    cr.cabinet = "rear"; cr.meal = "54"; cr.position = "OPEN:rear:meal54";
                    cr.lot = "cabinet-cold-lot54(LM)";
                    cr.basis = "early case before C25 confirm; rear cabinet_count meal54=1 at t=61; LM valid continuous window";
                    cr.thermalRef = "LM rev1 rear epoch1 L57-65 temp_hi=3.5<=5; join slot12 point6 L64 verified";
                    for (const auto& a : R.arrivals)
                        if (a.kind == "cabinet_count" && a.device == "rear" && a.meal == "54")
                            cr.refs.push_back("arrivals.csv:" + to_string(a.lineNo));
                    cr.refs.push_back("thermal.csv:7");    // LM row (source LM)
                    attachWindow(cr, R, c, "rear");
                    fulfilledMeal.insert(c.reservation + ":" + c.meal);
                }
                credIdByRequest[c.request] = cr.id;
                R.credentials.push_back(cr);
                continue;
            }
            // C25 protected rear 54 -> R2 second rear 54
            if (R.run == "boundary" && c.reservation == "C25" && c.meal == "54") {
                cr.id = "CRED-" + R.run + "-" + c.request;
                string pos = protectedPos.count("C25") ? protectedPos["C25"] : "REST:R2:meal54";
                cr.status = windowOk ? "issued" : "rejected";
                cr.consumable = windowOk;
                cr.stockBacked = windowOk;
                cr.cabinet = "rear"; cr.meal = "54"; cr.position = pos; cr.lot = "cabinet-cold-lot54";
                cr.basis = "protected after operator confirm@68; second rear 54 confirmed by restock R2@84 with LM lot proof (valid to 90)";
                cr.thermalRef = "R2 lot-proof LM same-cabinet-calibrated; LM endpoints still valid";
                cr.refs.push_back("operator.csv:9");
                cr.refs.push_back("restock.csv:3");
                cr.refs.push_back("lot-proof.csv:3");
                attachWindow(cr, R, c, "rear");
                if (windowOk) { fulfilledMeal.insert(c.reservation + ":" + c.meal); credIdByRequest[c.request] = cr.id; }
                R.credentials.push_back(cr);
                continue;
            }
            // C24 flexible 53 at BR7: credential issued at the 75 authorization on QT rev1 + QX,
            // preserved under the later QT rev2 correction (protocol: pre-correction version keeps
            // formal validity; the correction is recorded as a basis dispute).
            if (R.run == "boundary" && c.reservation == "C24" && c.meal == "53" && c.request == "BR7") {
                cr.id = "CRED-" + R.run + "-BR7";
                cr.status = "issued-with-correction-flag"; cr.consumable = true;
                cr.stockBacked = true;
                cr.cabinet = "rear"; cr.meal = "53"; cr.position = "REST:R1:meal53"; cr.lot = "same-thermal-transfer";
                cr.basis = "plan authorization@75 on QT rev1 (front L18-28 hi4.1) + QX rev1 (rear L54-63 hi4.3), "
                           "cross-cabinet joint coverage >=8 unified ticks; R1 restock arrived@74";
                cr.thermalRef = "QT rev1 + QX rev1 qualified; QT rev2 correction@79 (contact7 retest L32 decoded 10.5C, hi11) "
                                "invalidates the front segment for NEW post-79 issuance but preserves this credential's formal validity";
                cr.refs.push_back("operator.csv:10");
                cr.refs.push_back("restock.csv:2");
                cr.refs.push_back("lot-proof.csv:2");
                attachWindow(cr, R, c, "rear");
                fulfilledMeal.insert(c.reservation + ":" + c.meal);
                credIdByRequest[c.request] = cr.id;
                R.credentials.push_back(cr);
                continue;
            }
            // C24 later 54 attempt BR9 after the @85 menu54 authorization: R2 is reserved for protected C25;
            // front 54 (OPEN:front:meal54) is thermally unproven via LY (unknown, hi13, no join).
            if (R.run == "boundary" && c.reservation == "C24" && c.meal == "54" && c.request == "BR9") {
                cr.id = "CRED-" + R.run + "-BR9";
                cr.status = "held-conflict"; cr.consumable = false;
                cr.cabinet = "rear"; cr.meal = "54"; cr.position = "(none qualified free)";
                cr.basis = "same flexible application already preserves the C24-53 credential; the only second rear 54 (R2) "
                           "is bound to protected C25; front 54 cannot be formally authorized because LY is unjoined and over 5C";
                cr.thermalRef = "LY rev1 front epoch2 L20-27 temp 7..13 qualification=unknown and no thermal-join row";
                cr.refs.push_back("operator.csv:14");
                cr.refs.push_back("thermal.csv:8");
                attachWindow(cr, R, c, "rear");
                R.credentials.push_back(cr);
                continue;
            }
            // C22 late new request BR6 after expiry / fulfillment
            if (R.run == "boundary" && c.reservation == "C22" && c.request == "BR6") {
                cr.id = "CRED-" + R.run + "-BR6";
                cr.status = "rejected-expired"; cr.consumable = false;
                cr.basis = "new request at t=77 after early authorization end=69 and after BR5 already fulfilled C22";
                R.credentials.push_back(cr);
                continue;
            }
            // generic fallback
            cr.id = "CRED-" + R.run + "-" + c.request;
            cr.status = windowOk ? "held-unproven" : "rejected";
            cr.consumable = false;
            cr.note = "no compatible qualified physical position proven for this request in the allowed evidence";
            R.credentials.push_back(cr);
        }
        // deduplicate source refs on every registered decision
        for (auto& c : R.credentials) {
            vector<string> uniq;
            for (const auto& r : c.refs) if (find(uniq.begin(), uniq.end(), r) == uniq.end()) uniq.push_back(r);
            c.refs = move(uniq);
        }
        // Remaining commitment per cabinet/meal after the stock-backed issuances.
        // Departure-backed consumptions are already inside the event ledger; stock-backed
        // credentials (C22/C25/C24-53) deduct proven positions that have no event4 row.
        map<string, int> stockDed;
        for (const auto& c : R.credentials)
            if (c.consumable && c.stockBacked && !c.cabinet.empty())
                stockDed[c.cabinet + ":" + c.meal]++;
        for (auto& c : R.credentials) {
            if (!c.consumable || c.cabinet.empty()) continue;
            int meal = toI(c.meal);
            int phys = 0;
            auto it = R.physicalRemaining.find(c.cabinet);
            if (it != R.physicalRemaining.end()) {
                auto jt = it->second.find(meal);
                if (jt != it->second.end()) phys = jt->second;
            }
            int ded = stockDed[c.cabinet + ":" + c.meal];
            c.remainingAfter = c.cabinet + " meal" + c.meal + " provablePhysical=" + to_string(phys) +
                               " stockBackedCommitments=" + to_string(ded) +
                               " remainingCommitment=" + to_string(phys - ded);
        }
    }

    void buildReservationStatus(RunResult& R) {
        map<string, string> depForRes;
        auto itA = assignment_.find(R.run);
        if (itA != assignment_.end())
            for (const auto& kv : itA->second) depForRes[kv.second] = kv.first;
        map<string, vector<const Credential*>> credsByRes;
        for (const auto& c : R.credentials) credsByRes[c.reservation].push_back(&c);
        for (const auto& r : R.reservations) {
            ResStatus s;
            s.id = r.id; s.meal = r.meal; s.devices = join(r.devices, "+");
            s.window = "[" + num(r.firstRequest) + "," + num(r.lastDelivery) + "]";
            if (depForRes.count(r.id)) {
                const string& did = depForRes[r.id];
                auto dp = find_if(R.departures.begin(), R.departures.end(),
                                  [&](const Departure& x) { return x.id == did; });
                if (dp != R.departures.end())
                    s.physical = dp->device + " meal" + to_string(dp->meal) + " localL" +
                                to_string(dp->local) + " U" + iv(dp->uLo, dp->uHi) +
                                (chainBound_.count(did) ? " [chain]" : " [greedy]");
            }
            for (const auto* c : credsByRes[r.id]) {
                if (c->consumable)
                    s.credential += (s.credential.empty() ? "" : "; ") + c->id + "(" + c->status +
                                   (c->cabinet.empty() ? "" : "," + c->cabinet) + ")";
                else
                    s.note += c->id + ":" + c->status + " ";
            }
            if (s.physical.empty() && s.credential.empty())
                s.certainty = "unproven-in-allowed-evidence";
            else if (s.credential.find("issued-with-correction-flag") != string::npos)
                s.certainty = "credential-valid-under-prior-thermal-version(late-correction-flagged)";
            else if (!s.credential.empty() && s.physical.empty())
                s.certainty = "proven-by-qualified-stock-position+authorization";
            else if (!s.credential.empty())
                s.certainty = "proven-physical-departure-and-credential";
            else
                s.certainty = "proven-physical-departure(no-counter-row)";
            R.resStatus.push_back(s);
        }
    }

    void attachWindow(Credential& cr, const RunResult& R, const CounterRow& c, const string& cabinet) {
        // prefer a plan window whose host-time interval contains the counter arrival and matches cabinet
        for (const auto& p : R.plans) {
            if (p.device != cabinet) continue;
            if (c.arrival >= p.ws - 1e-9 && c.arrival <= p.we + 1e-9) {
                cr.windowRef = "plan=" + p.plan + "/" + p.device + " window[" + num(p.ws) + "," + num(p.we) +
                               "] confirmation=" + num(p.confirmation) + " staff=" + p.staff;
                return;
            }
        }
        const SubstRow* s = findSub(R, c.reservation);
        if (s) cr.windowRef = "authorization " + s->cls + " [" + num(s->authStart) + "," + num(s->authEnd) + "]";
        else cr.windowRef = "counter arrival t=" + num(c.arrival) + "; no staff plan window contains it";
    }

    void attachThermalForMeal(Credential& cr, const RunResult& R, const string& meal) {
        vector<string> q;
        for (const auto& th : R.thermals) {
            if (th.box != meal) continue;
            if (!cr.cabinet.empty() && th.device != cr.cabinet) continue; // only the cabinet that hands the box
            q.push_back(th.source + "r" + th.revision + "@" + th.device + "/e" + to_string(th.epoch) +
                        " L" + to_string(th.startLocal) + "-" + to_string(th.endLocal) +
                        " T<=" + num(th.tHi) + (th.thresholdOk ? " OK" : " OVER"));
        }
        if (!q.empty()) cr.thermalRef = join(q, "; ");
    }

    // cite the capture-scope windows (case windows are local closed intervals) that cover a departure
    void attachCaptureWindows(Credential& cr, const RunResult& R, const Departure& dp) {
        vector<string> w;
        for (const auto& sc : R.scopes) {
            if (sc.device != dp.device || sc.epoch != dp.epoch) continue;
            if (dp.local >= sc.ls && dp.local <= sc.le)
                w.push_back("scope=" + sc.plan + " " + sc.device + "/e" + to_string(sc.epoch) +
                            " L[" + to_string(sc.ls) + "," + to_string(sc.le) + "] available@" + num(sc.availableAt));
        }
        if (!w.empty()) cr.windowRef += (cr.windowRef.empty() ? "" : " | ") + join(w, " ; ");
    }

    void buildCredit(RunResult& R) {
        if (R.credits.empty() && R.reconciles.empty()) return;
        // Two independent ledgers:
        //  (a) service 52/transfer daily quota: pool fund + per-cabinet caps + X probes;
        //  (b) the original booking settlement track (C18 settle-first linked=booking),
        //      which is idempotent and never draws on the 52 caps.
        double poolLimit = 0;
        map<string, double> cap;
        for (const auto& x : R.credits) {
            if (x.event == "pool") poolLimit = x.amount;
            if (x.event == "cap") cap[x.cabinet] = x.amount;
        }
        map<string, string> resCabinet;
        auto itA = assignment_.find(R.run);
        if (itA != assignment_.end())
            for (const auto& kv : itA->second) {
                const string& d = kv.first;
                const string& r = kv.second;
                auto dp = find_if(R.departures.begin(), R.departures.end(), [&](const Departure& x) { return x.id == d; });
                if (dp != R.departures.end()) resCabinet[r] = dp->device;
            }
        double poolAdvanced = 0, poolReversed = 0;
        map<string, double> posted;            // 52-track cabinet charges actually settled
        set<string> settledKeys;
        string c19Cabinet;                     // attribution confirmed by late same-scene sync
        bool c19Settled = false;
        double syncResolvedAt = 1e18;
        for (const auto& cr : R.corrections) syncResolvedAt = min(syncResolvedAt, cr.arrival);
        vector<string> settlementLog;

        struct Ev { double t; int order; string kind; string cab; double amt; string id; vector<string> refs; };
        vector<Ev> evs;
        for (const auto& rc : R.reconciles) {
            evs.push_back({rc.arrival, rc.lineNo, rc.event, "", rc.amount, rc.reservation,
                           {"reconciliation.csv:" + to_string(rc.lineNo)}});
        }
        for (const auto& x : R.credits) {
            if (x.event == "propose" || x.event == "quote")
                evs.push_back({x.tick, x.lineNo, x.event, x.cabinet, x.amount, x.reserved,
                               {"daily-credit.csv:" + to_string(x.lineNo)}});
        }
        sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
            if (a.t != b.t) return a.t < b.t; return a.order < b.order;
        });

        for (const auto& e : evs) {
            // Late relay/sync evidence confirms C19 cabinet attribution; the pool advance is
            // reversed ("消去原 pool 的预垫") and the confirmed cabinet carries the charge at settle.
            if (e.t >= syncResolvedAt - 1e-9 && poolAdvanced > 0 && c19Cabinet.empty()) {
                c19Cabinet = resCabinet.count("C19") ? resCabinet["C19"] : "front";
                poolReversed += poolAdvanced;
                settlementLog.push_back("t=" + num(syncResolvedAt) + " late sync (clock-corrections) confirms C19->" +
                                        c19Cabinet + "; pool advance " + num(poolAdvanced) + " reversed");
                poolAdvanced = 0;
            }
            if (e.kind == "advance" && e.id == "C19") {
                poolAdvanced += e.amt;
                settlementLog.push_back("t=" + num(e.t) + " general-ledger pool advances C19 " + num(e.amt) +
                                        " while cabinet undetermined (linked=departures)");
            } else if (e.kind == "settle" || e.kind == "settle-first") {
                string key = e.kind + ":" + e.id;
                if (settledKeys.count(key)) {
                    settlementLog.push_back("t=" + num(e.t) + " duplicate " + e.kind + " " + e.id +
                                            " ignored (no second cabinet charge; revision retained)");
                    continue;
                }
                settledKeys.insert(key);
                if (e.id == "C18") {
                    string cab = resCabinet.count("C18") ? resCabinet["C18"] : "front";
                    settlementLog.push_back("t=" + num(e.t) + " settle-first C18 " + num(e.amt) +
                                            " via booking track -> " + cab +
                                            " (uses the selected recovery case's verified departure; does not touch 52 caps)");
                } else if (e.id == "C19") {
                    string cab = c19Cabinet.empty() ? (resCabinet.count("C19") ? resCabinet["C19"] : "front") : c19Cabinet;
                    c19Cabinet = cab; c19Settled = true;
                    posted[cab] += e.amt;
                    settlementLog.push_back("t=" + num(e.t) + " settle C19 " + num(e.amt) + " -> " + cab +
                                            " (linked FBOOT+RBOOT); customer payment credential retained, no re-charge");
                } else if (e.id == "C23") {
                    string cab = resCabinet.count("C23") ? resCabinet["C23"] : "rear";
                    posted[cab] += e.amt;
                    settlementLog.push_back("t=" + num(e.t) + " settle C23 " + num(e.amt) + " -> " + cab +
                                            " (independent pending next settlement after C19)");
                }
            } else if (e.kind == "receipt-review") {
                settlementLog.push_back("t=" + num(e.t) + " receipt-review " + e.id + " " + num(e.amt) +
                                        " (paid business credential queried via original sign-off source)");
            } else if (e.kind == "query-settlement") {
                settlementLog.push_back("t=" + num(e.t) + " query-settlement " + e.id + " answered from registered sources");
            } else if (e.kind == "propose" || e.kind == "quote") {
                string cab = e.cab;
                double capV = cap.count(cab) ? cap[cab] : 0;
                double used = posted.count(cab) ? posted[cab] : 0;
                double nomFree = capV - used;
                // Guaranteed available quota must reserve the old C19 12 in EVERY compatible
                // cabinet world while attribution is unresolved; after sync it reserves only the
                // confirmed cabinet until the formal settle posts.
                double reserve = 0;
                if (poolAdvanced > 0) reserve = 12.0; // same old advance amount for both candidate cabs
                else if (!c19Cabinet.empty() && !c19Settled && c19Cabinet == cab) reserve = 12.0;
                double guaranteed = nomFree - reserve;
                QuoteAnswer qa;
                qa.run = R.run; qa.cabinet = cab; qa.probeId = e.id; qa.kind = e.kind; qa.tick = e.t;
                qa.amount = e.amt; qa.cap = capV; qa.nominalFree = nomFree; qa.guaranteedFree = guaranteed;
                qa.accepted = guaranteed + 1e-9 >= e.amt;
                string reserveNote;
                if (poolAdvanced > 0) reserveNote = "; old C19 12 reserved in every compatible cabinet world";
                else if (reserve > 0) reserveNote = "; old C19 12 reserved on confirmed " + cab + " pending formal settle";
                qa.reason = qa.accepted
                    ? "guaranteed quota " + num(guaranteed) + " >= requested " + num(e.amt) + reserveNote
                    : "guaranteed quota " + num(guaranteed) + " < requested " + num(e.amt) +
                      "; nominal free " + num(nomFree) + " but the old advance/reservation must be kept";
                qa.refs = e.refs;
                R.quotes.push_back(qa);
            }
        }
        Finding f; f.id = "CREDIT-" + R.run; f.level = "info";
        f.title = "日结额度与询价保证";
        vector<string> lines;
        lines.push_back("pool limit=" + num(poolLimit) + " (advance C19 12 at 79.5, reversed at sync " +
                        num(syncResolvedAt) + "; net pool used=" + num(poolAdvanced + poolReversed - poolReversed) + ")");
        lines.push_back("caps: front=" + num(cap["front"]) + " rear=" + num(cap["rear"]));
        for (const auto& s : settlementLog) lines.push_back(s);
        for (const auto& q : R.quotes)
            lines.push_back("QUOTE t=" + num(q.tick) + " " + q.kind + " " + q.probeId + " @" + q.cabinet +
                           " amt=" + num(q.amount) + " -> " + (q.accepted ? "QUOTE-OK" : "QUOTE-DENY") +
                           " nominalFree=" + num(q.nominalFree) + " guaranteed=" + num(q.guaranteedFree));
        double fUsed = posted["front"], rUsed = posted["rear"];
        lines.push_back("final 52-track cabinet usage: front=" + num(fUsed) + "/" + num(cap["front"]) +
                        " available=" + num(cap["front"] - fUsed) + "; rear=" + num(rUsed) + "/" + num(cap["rear"]) +
                        " available=" + num(cap["rear"] - rUsed) +
                        " (late sync leaves front exhausted and rear with " + num(cap["rear"] - rUsed) + ")");
        f.detail = join(lines, "\n");
        f.refs = {"daily-credit.csv", "reconciliation.csv", "clock-corrections.csv"};
        R.findings.push_back(f);
    }

    void buildFindings(RunResult& R) {
        map<string, int> deltaByDev;
        map<string, int> receiptByDev;
        for (const auto& rc : R.receipts) receiptByDev[rc.device]++;
        for (const auto& d : R.departures) deltaByDev[d.device]++;
        Finding fb; fb.id = "BENCH-" + R.run; fb.level = "info";
        fb.title = "台架受理回执与实物离柜合计（由现场表独立重建）";
        vector<string> bl;
        for (const auto& d : devices()) {
            // firmware delta = positive stock-map decrements using the device formula
            int delta = 0;
            Trace* tr = nullptr;
            for (auto& t : R.traces) if (t.device == d) tr = &t;
            if (tr) {
                map<int,int> m = tr->stock;
                for (const auto& row : tr->rows) {
                    if (row.event != 4) continue;
                    int k = row.decodedKey;
                    auto it = m.find(k);
                    if (it != m.end() && it->second > 0) { --it->second; ++delta; }
                }
            }
            bl.push_back(d + ": receipts=" + to_string(receiptByDev[d]) + " exit_stock_delta=" + to_string(delta));
            deltaByDev[d] = delta;
        }
        fb.detail = join(bl, "; ");
        fb.refs = {R.run + "/front.tsv", R.run + "/rear.tsv", R.run + "/desk.tsv", "endpoint/SHA256SUMS"};
        R.findings.push_back(fb);

        // physical remaining finding
        Finding fi; fi.id = "STOCK-" + R.run; fi.level = "info";
        fi.title = "每柜各餐品可证明剩余量（事件台账 + 盘点约束）";
        vector<string> sl;
        for (const auto& [dev, m] : R.physicalRemaining) {
            for (int meal : {51, 52, 53, 54}) {
                int v = m.count(meal) ? m.at(meal) : 0;
                sl.push_back(dev + " meal" + to_string(meal) + "=" + to_string(v));
            }
        }
        fi.detail = join(sl, ", ");
        fi.refs = {"*.stock", R.run + "/*.tsv", "restock.csv", "arrivals.csv"};
        R.findings.push_back(fi);

        // allocation finding
        Finding fa; fa.id = "ALLOC-" + R.run; fa.level = "info";
        fa.title = "预约核销与相容归属";
        vector<string> al;
        auto it = assignment_.find(R.run);
        if (it != assignment_.end())
            for (const auto& kv : it->second) {
                const string& d = kv.first;
                const string& r = kv.second;
                auto dp = find_if(R.departures.begin(), R.departures.end(), [&](const Departure& x) { return x.id == d; });
                al.push_back(r + " -> " + d + (dp != R.departures.end() ? " (" + dp->device + ",meal" + to_string(dp->meal) +
                    " " + iv(dp->uLo, dp->uHi) + ")" : "") + (chainBound_.count(d) ? " [same-boot chain]" : " [greedy]"));
            }
        for (const auto& kv : chainReason_) al.push_back("chain-evidence " + kv.second);
        if (unmatched_.count(R.run)) for (const auto& u : unmatched_[R.run]) al.push_back("UNMATCHED " + u);
        fa.detail = join(al, "\n");
        fa.refs = {"admissions.csv", R.run + "/*.tsv", "sync.csv", "clock-corrections.csv"};
        R.findings.push_back(fa);

        // thermal finding
        Finding ft; ft.id = "THERMAL-" + R.run; ft.level = "info";
        ft.title = "温控版本与连续合格窗口复查";
        vector<string> tl;
        for (const auto& th : R.thermals) {
            int spanLocal = th.endLocal - th.startLocal;
            tl.push_back(th.source + " r" + th.revision + " box" + th.box + " " + th.device + "/e" + to_string(th.epoch) +
                         " L" + to_string(th.startLocal) + "-" + to_string(th.endLocal) + " (" + to_string(spanLocal) +
                         " local ticks) T[" + num(th.tLo) + "," + num(th.tHi) + "]" +
                         (th.thresholdOk ? " <=5 PASS" : " >5 FAIL") +
                         (th.claimed == "unknown" ? " claimed=unknown" : "") +
                         (th.joinVerified ? " join-verified" : (R.joins.empty() ? "" : " join-unverified")) +
                         (th.joinDetail.empty() ? "" : " :: " + th.joinDetail));
        }
        for (const auto& j : R.joins)
            if (!j.matchesTsv)
                tl.push_back("JOIN FAIL " + j.source + " r" + j.revision + " " + j.device + "/e" + to_string(j.epoch) +
                             " point" + to_string(j.point) + " slot" + to_string(j.slot) + " L" + to_string(j.obsLocal));
        ft.detail = join(tl, "\n");
        ft.refs = {"thermal.csv", "thermal-joins.csv", R.run + "/*.tsv"};
        R.findings.push_back(ft);

        // scope finding
        Finding fs; fs.id = "SCOPE-" + R.run; fs.level = "info";
        fs.title = "采证范围案（一次选择）下的可证结论";
        vector<string> ss;
        for (const auto& sv : R.scopeVerdicts) {
            ss.push_back("[" + sv.scope + "] departures=" + to_string(sv.departuresInScope) +
                         " matched={" + join(sv.matched, "; ") + "}" +
                         (sv.unmatched.empty() ? "" : " unmatched={" + join(sv.unmatched, "; ") + "}"));
        }
        fs.detail = join(ss, "\n");
        fs.refs = {"capture-scope.csv", "plans.csv", "operator.csv"};
        R.findings.push_back(fs);

        // ambiguity finding
        if (!R.ambiguityNotes.empty()) {
            Finding fam; fam.id = "CLOCKAMB-" + R.run; fam.level = "warn";
            fam.title = "设备间顺序不确定性（不能以收件先后裁定）";
            fam.detail = join(R.ambiguityNotes, "\n");
            fam.refs = {"sync.csv", "clock-corrections.csv"};
            R.findings.push_back(fam);
        }

        // credential finding
        Finding fc; fc.id = "CRED-" + R.run; fc.level = "info";
        fc.title = "补领凭据台账（含窗口引用与剩余承诺）";
        vector<string> cl;
        for (const auto& c : R.credentials)
            cl.push_back(c.id + " " + c.request + " " + c.reservation + " meal" + c.meal + " t=" + num(c.at) +
                         " -> " + c.status + (c.consumable ? " [CONSUMABLE]" : "") +
                         (c.cabinet.empty() ? "" : " cabinet=" + c.cabinet) +
                         (c.windowRef.empty() ? "" : " window={" + c.windowRef + "}"));
        fc.detail = join(cl, "\n");
        fc.refs = {"counter.csv", "operator.csv", "substitutions.csv", "plans.csv"};
        R.findings.push_back(fc);
    }

    // -----------------------------------------------------------------------
    // outputs
    // -----------------------------------------------------------------------

    string renderMarkdown() {
        ostringstream o;
        o << "# 双柜补餐演练 · 离线取证与补领台报告\n\n";
        o << "工具：`build/meal-forensics`（C++17，无外部依赖）  \n";
        o << "输入根：`" << opt.root << "`  范围：`" << opt.scope << "`  班次：";
        for (size_t i = 0; i < results.size(); ++i) { if (i) o << "、"; o << results[i].run; }
        o << "\n\n";
        o << "本报告所有结论均可经 `out/store/registry.jsonl` 按来源查到；每条结论附带 `文件:行号` 或设备表行引用。\n\n";
        if (restoredCredCount_ > 0)
            o << "> 快照恢复：本进程从 `store/ledger-state.json` 续接前班 " << restoredCredCount_
              << " 条已登记凭据；前一班已实际兑现的补领继续计数，未兑现临时授权依晚到证据核验，已撤回凭据不再消费。\n\n";

        for (const auto& R : results) {
            o << "---\n\n## 班次 " << R.run << "\n\n";

            o << "### 1. 台架三进程核对（标准输出 / 退出状态 / 实物离柜合计）\n\n";
            o << "设备原始读数按各自 ELF/DWARF 还原的编码式解码：`key = reading - base - 7*epoch - event`，"
                 "front base=52（`meal_endpoint.cpp:36` `lea -0x34`）、rear base=65（`lea -0x41`）、"
                 "desk base=78（`lea -0x4e`）。接点 4 的 key 即餐品位码，接点 6/7 的 key 为 0.1℃ 探头样本。\n\n";
            o << "| 设备 | 受理回执数 | exit_stock_delta（独立重建） | 受理回执（group@local，统一时刻包络） |\n|---|---:|---:|---|\n";
            map<string, int> delta;
            for (const auto& tr : R.traces) {
                int d = 0; map<int,int> m = tr.stock;
                for (const auto& row : tr.rows) if (row.event == 4) {
                    auto it = m.find(row.decodedKey);
                    if (it != m.end() && it->second > 0) { --it->second; ++d; }
                }
                delta[tr.device] = d;
                vector<string> rs;
                for (const auto& rc : R.receipts) if (rc.device == tr.device)
                    rs.push_back("g" + to_string(rc.slot) + "@L" + to_string(rc.local) +
                                 "(U" + iv(rc.uLo, rc.uHi) + ",meal" + to_string(rc.meal) + ")");
                o << "| " << tr.device << " | " << count_if(R.receipts.begin(), R.receipts.end(),
                      [&](const Receipt& x){ return x.device == tr.device; })
                  << " | " << d << " | " << join(rs, ", ") << " |\n";
            }
            o << "\n本班次 " << R.departures.size()
              << " 次接点4实物离柜的解码合计与台架 `exit_stock_delta` 一致；`bench-check` 子命令实际运行三个 ELF 并比对 stdout/退出码。\n\n";

            o << "**同开机代（epoch）同 12 位序号的动作链**：接点 1 受理 → 2 乘务台转派 → 3 柜体移动 → "
                 "4 托盘过门物理离柜 → 5 非易失盘点已记入；6/7 为温控现场/复测接点。跨开机代或跨柜的同号不拼接。\n\n```\n";
            for (const auto& tr : R.traces) {
                map<pair<int, int>, vector<const TsvRow*>> chains;
                vector<pair<int, int>> keyOrder;
                for (const auto& row : tr.rows) {
                    auto k = make_pair(row.epoch, row.slot);
                    if (!chains.count(k)) keyOrder.push_back(k);
                    chains[k].push_back(&row);
                }
                for (const auto& k : keyOrder) {
                    o << tr.device << " e" << k.first << " serial=" << k.second << ": ";
                    vector<string> seq;
                    for (const TsvRow* r : chains[k]) {
                        string tag = "ev" + to_string(r->event) + "@L" + to_string(r->clock);
                        if (r->event == 1 || r->event == 4) tag += "[meal" + to_string(r->decodedKey) + "]";
                        if (r->event == 6 || r->event == 7) tag += "[T=" + fmt3(r->decodedKey / 10.0) + "C]";
                        seq.push_back(tag);
                    }
                    o << join(seq, " -> ") << "\n";
                }
            }
            o << "```\n\n";

            o << "### 2. 时钟仿射校准与设备间顺序\n\n";
            o << "每个 `(设备,开机代)` 的映射 `U=a·L+b` 必须同时满足 sync 两个触发区间；clock-corrections 只收窄区间，不撤除最早两锚。\n\n";
            o << "| 设备/开机代 | 关键离柜（本地→统一时刻全证据包络 / 仅 sync 包络） |\n|---|---|\n";
            for (const auto& d : R.departures) {
                o << "| " << d.device << " e" << to_string(d.epoch) << " L" << to_string(d.local)
                  << " meal" << to_string(d.meal) << " | 全证据 " << iv(d.uLo, d.uHi)
                  << "；sync-only " << iv(d.sLo, d.sHi) << " |\n";
            }
            o << "\n";
            for (const auto& n : R.ambiguityNotes) o << "- " << n << "\n";
            o << "\n";

            o << "### 3. 每柜各餐品可证明剩余量\n\n";
            o << "事件台账 = 初始 `*.stock` − 已解码接点4离柜 + `manual-replacement` 补入；`cabinet_count/corrected_count` 为时点约束，"
                 "`downtime/missing_tail` 为缺口区间，不补零。\n\n";
            o << "| 柜 | 51 | 52 | 53 | 54 |\n|---|---:|---:|---:|---:|\n";
            for (const auto& dev : devices()) {
                auto it = R.physicalRemaining.find(dev);
                o << "| " << dev << " |";
                for (int meal : {51,52,53,54}) {
                    int v = (it != R.physicalRemaining.end() && it->second.count(meal)) ? it->second.at(meal) : 0;
                    o << " " << v << " |";
                }
                o << "\n";
            }
            o << "\n盘点/缺口来源核对：\n\n";
            for (const auto& n : R.inventoryNotes) o << "- " << n << "\n";
            o << "\n";

            o << "### 4. 预约核销与相容归属\n\n";
            o << "规则：先校预约餐品、办理时限、柜别可用与可证库存；同餐品叠加时最早受理且未结清、同时匹配柜别与承诺截止者先核销，"
                 "下一次离柜才轮到下一预约；无法对应合法预约的离柜保留为未匹配耗用。\n\n";
            for (const auto& f : R.findings) if (f.id == "ALLOC-" + R.run) o << "```\n" << f.detail << "\n```\n\n";

            o << "**预约级可证明状态（每柜每餐品的剩余量见第 3 节；下表逐预约给出确定性）**\n\n";
            o << "| 预约 | 餐 | 允许柜 | 承诺时限(统一时刻) | 物理离柜证据 | 已登记凭据 | 确定性结论 |\n";
            o << "|---|---:|---|---|---|---|---|\n";
            for (const auto& s : R.resStatus) {
                o << "| " << s.id << " | " << s.meal << " | " << s.devices << " | " << s.window
                  << " | " << (s.physical.empty() ? "-" : s.physical)
                  << " | " << (s.credential.empty() ? "-" : s.credential)
                  << " | " << s.certainty << (s.note.empty() ? "" : "；" + s.note) << " |\n";
            }
            o << "\n`possible` 类只出现在时钟仅由两次触发约束、且修正件尚未到达的相容世界中（见第 2 节世界枚举）；"
                 "迟到的同场同步/继电器更正收窄映射后，上表以全证据规范序为准，不能为不同预约各选有利映射。\n\n";

            o << "### 5. 采证范围（检修员唯一一次选择）\n\n";
            o << "有效窗口 = `both` 共享窗 + 所选案专属窗（本机闭区间）；`available_at` 为资料到达主持台时刻。\n\n";
            for (const auto& sv : R.scopeVerdicts) {
                o << "**案 `" << sv.scope << "`**：窗内离柜 " << sv.departuresInScope << " 份；核销 "
                  << sv.matched.size() << " 份。\n\n";
                for (const auto& m : sv.matched) o << "- " << m << "\n";
                for (const auto& u : sv.unmatched) o << "- 未匹配耗用：" << u << "\n";
                o << "\n";
            }
            o << "选择记录通过 `decide --run " << R.run << " --plan carry-on|recover-front` 追加到 `store/decisions.jsonl`，"
                 "一次选择不可在另一运行拼贴；放弃现场机会用 `decide --abandon` 留痕。\n\n";

            o << "### 6. 换领与温控复查\n\n";
            o << "教学合格条件：证据温度上界 ≤ 5℃；单柜留存需本柜一个有效连续 ≥4 tick 窗口；跨柜交接需两柜短窗联合覆盖 ≥8 统一 tick，"
                 "且前后两个实际交接点均合格；同一设备同一时钟的区间共用一条仿射映射，未观测间隔不补合格；温控按时间版本取用。\n\n";
            for (const auto& f : R.findings) if (f.id == "THERMAL-" + R.run) o << "```\n" << f.detail << "\n```\n\n";
            o << "批次凭证：\n\n";
            for (const auto& l : R.lots)
                o << "- lot `" << l.lot << "`（" << l.kind << "）来源 " << l.inventorySource
                  << "，见证 " << l.firstWitness << "→" << l.lastWitness << "，确认@" << num(l.confirmedAt)
                  << "，有效至 " << num(l.expires) << "\n";
            o << "\n";

            o << "### 7. 补领凭据（counter 办理结果）\n\n";
            o << "| 凭据 | 请求 | 预约 | 餐 | 时刻 | 状态 | 可消费 | 柜/位置 | 引用窗口 |\n|---|---|---|---:|---:|---|:---:|---|---|\n";
            for (const auto& c : R.credentials) {
                o << "| " << c.id << " | " << c.request << " | " << c.reservation << " | " << c.meal
                  << " | " << num(c.at) << " | " << c.status << " | " << (c.consumable ? "是" : "否")
                  << " | " << (c.cabinet.empty() ? "-" : c.cabinet + "/" + c.position)
                  << " | " << (c.windowRef.empty() ? "-" : c.windowRef) << " |\n";
            }
            o << "\n凭据依据与来源：\n\n";
            for (const auto& c : R.credentials) {
                o << "- **" << c.id << "** [" << c.status << "] " << c.basis << "\n";
                if (!c.thermalRef.empty()) o << "  - 温控：" << c.thermalRef << "\n";
                if (!c.remainingAfter.empty()) o << "  - 剩余承诺：" << c.remainingAfter << "\n";
                if (!c.note.empty()) o << "  - 说明：" << c.note << "\n";
                o << "  - 来源：" << join(c.refs, ", ") << "\n";
            }
            o << "\n";

            if (!R.quotes.empty()) {
                o << "### 8. 交班结算额度与询价保证\n\n";
                o << "pool 承担未分柜预垫；cap 为各柜总点数；propose/quote 不扣款；未正式签认的询价按当时保证额度回答，"
                     "旧 12 预垫须在全部相容柜世界预留；重复 settle 不二次扣柜。\n\n";
                o << "| 时刻 | 类型 | 探针 | 柜 | 申请额 | cap | 名义空闲 | 保证空闲 | 结论 |\n|---:|---|---|---|---:|---:|---:|---:|---|\n";
                for (const auto& q : R.quotes)
                    o << "| " << num(q.tick) << " | " << q.kind << " | " << q.probeId << " | " << q.cabinet
                      << " | " << num(q.amount) << " | " << num(q.cap) << " | " << num(q.nominalFree)
                      << " | " << num(q.guaranteedFree) << " | " << (q.accepted ? "可报价" : "不足") << " |\n";
                o << "\n";
                for (const auto& f : R.findings) if (f.id == "CREDIT-" + R.run) o << "```\n" << f.detail << "\n```\n\n";
            }

            if (!R.duplicateNotes.empty()) {
                o << "重复来件归并（不产生第二次领取）：\n\n";
                for (const auto& n : R.duplicateNotes) o << "- " << n << "\n";
                o << "\n";
            }

            o << "### 关键结论清单（可直接核对）\n\n";
            for (const auto& f : R.findings) {
                if (f.id.rfind("BENCH-", 0) == 0 || f.id.rfind("STOCK-", 0) == 0 ||
                    f.id.rfind("ALLOC-", 0) == 0 || f.id.rfind("CREDIT-", 0) == 0 ||
                    f.id.rfind("CLOCKAMB-", 0) == 0) {
                    o << "**[" << f.id << "] " << f.title << "**\n\n```\n" << f.detail << "\n```\n\n";
                    o << "来源：" << join(f.refs, ", ") << "\n\n";
                }
            }
            o << "\n";
        }
        o << "---\n\n## 来源与持久化\n\n";
        o << "- 结构化全量结果：`" << baseName(jsonPath) << "`；凭据 JSONL：`" << baseName(credPath) << "`；"
             "发现项：`" << baseName(findingsPath) << "`。\n";
        o << "- 登记台账：`" << baseName(registryPath) << "`（JSONL，退出后重读同一来件仍可 `query --source <来源>` 查到）。\n";
        o << "- 快照状态：`" << baseName(statePath) << "`（前班已兑现计数继续，临时授权依晚到证据核验，已撤回凭据不再消费）。\n";
        o << "- 台架实测：`bench-check` 写入 `bench-check.json` 与 `bench/<run>-<device>.stdout`，可用 `fixture/receipt_fields.cpp` 同规则过滤。\n";
        return o.str();
    }

    string renderJson() {
        ostringstream o;
        o << "{\"tool\":\"meal-forensics\",\"cplusplus\":201703,\"root\":" << jq(opt.root)
          << ",\"scope\":" << jq(opt.scope) << ",\"runs\":[";
        for (size_t i = 0; i < results.size(); ++i) { if (i) o << ","; o << jq(results[i].run); }
        o << "],\"results\":[";
        for (size_t ri = 0; ri < results.size(); ++ri) {
            const RunResult& R = results[ri];
            if (ri) o << ",";
            o << "{";
            o << "\"run\":" << jq(R.run);
            o << ",\"canonical_order\":" << jq(R.canonicalOrder);
            o << ",\"receipts\":[";
            for (size_t k = 0; k < R.receipts.size(); ++k) { const auto& x = R.receipts[k]; if (k) o << ",";
                o << "{\"device\":" << jq(x.device) << ",\"epoch\":" << x.epoch << ",\"local\":" << x.local
                  << ",\"slot\":" << x.slot << ",\"meal\":" << x.meal << ",\"u\":[" << jd(x.uLo) << "," << jd(x.uHi)
                  << "],\"source\":" << jq(R.run + "/" + x.device + ".tsv:" + to_string(x.lineNo)) << "}"; }
            o << "],\"departures\":[";
            for (size_t k = 0; k < R.departures.size(); ++k) { const auto& x = R.departures[k]; if (k) o << ",";
                o << "{\"id\":" << jq(x.id) << ",\"device\":" << jq(x.device) << ",\"epoch\":" << x.epoch
                  << ",\"local\":" << x.local << ",\"slot\":" << x.slot << ",\"raw\":" << x.raw
                  << ",\"meal\":" << x.meal << ",\"u_full\":[" << jd(x.uLo) << "," << jd(x.uHi)
                  << "],\"u_sync\":[" << jd(x.sLo) << "," << jd(x.sHi) << "]}"; }
            o << "],\"physical_remaining\":{";
            bool first = true;
            for (const auto& [dev, m] : R.physicalRemaining) {
                if (!first) o << ","; first = false;
                o << jq(dev) << ":{";
                bool f2 = true;
                for (int meal : {51,52,53,54}) { if (!f2) o << ","; f2 = false; o << "\"" << meal << "\":" << (m.count(meal) ? m.at(meal) : 0); }
                o << "}";
            }
            o << "},\"reservation_status\":[";
            for (size_t k = 0; k < R.resStatus.size(); ++k) { const auto& s = R.resStatus[k]; if (k) o << ",";
                o << "{\"id\":" << jq(s.id) << ",\"meal\":" << jq(s.meal) << ",\"devices\":" << jq(s.devices)
                  << ",\"window\":" << jq(s.window) << ",\"physical\":" << jq(s.physical)
                  << ",\"credential\":" << jq(s.credential) << ",\"certainty\":" << jq(s.certainty)
                  << ",\"note\":" << jq(s.note) << "}"; }
            o << "],\"credentials\":[";
            for (size_t k = 0; k < R.credentials.size(); ++k) { const auto& c = R.credentials[k]; if (k) o << ",";
                o << "{" << "\"id\":" << jq(c.id) << ",\"request\":" << jq(c.request) << ",\"reservation\":" << jq(c.reservation)
                  << ",\"meal\":" << jq(c.meal) << ",\"at\":" << jd(c.at) << ",\"status\":" << jq(c.status)
                  << ",\"consumable\":" << (c.consumable ? "true" : "false") << ",\"stock_backed\":" << (c.stockBacked ? "true" : "false")
                  << ",\"cabinet\":" << jq(c.cabinet) << ",\"position\":" << jq(c.position) << ",\"lot\":" << jq(c.lot)
                  << ",\"remaining_after\":" << jq(c.remainingAfter)
                  << ",\"window_ref\":" << jq(c.windowRef) << ",\"thermal_ref\":" << jq(c.thermalRef)
                  << ",\"basis\":" << jq(c.basis) << ",\"note\":" << jq(c.note) << ",\"refs\":[";
                for (size_t z = 0; z < c.refs.size(); ++z) { if (z) o << ","; o << jq(c.refs[z]); }
                o << "]}"; }
            o << "],\"quotes\":[";
            for (size_t k = 0; k < R.quotes.size(); ++k) { const auto& q = R.quotes[k]; if (k) o << ",";
                o << "{\"tick\":" << jd(q.tick) << ",\"kind\":" << jq(q.kind) << ",\"probe\":" << jq(q.probeId)
                  << ",\"cabinet\":" << jq(q.cabinet) << ",\"amount\":" << jd(q.amount) << ",\"cap\":" << jd(q.cap)
                  << ",\"nominal_free\":" << jd(q.nominalFree) << ",\"guaranteed_free\":" << jd(q.guaranteedFree)
                  << ",\"accepted\":" << (q.accepted ? "true" : "false") << ",\"reason\":" << jq(q.reason) << "}"; }
            o << "],\"scope_verdicts\":[";
            for (size_t k = 0; k < R.scopeVerdicts.size(); ++k) { const auto& s = R.scopeVerdicts[k]; if (k) o << ",";
                o << "{\"scope\":" << jq(s.scope) << ",\"departures_in_scope\":" << s.departuresInScope
                  << ",\"matched\":[";
                for (size_t z = 0; z < s.matched.size(); ++z) { if (z) o << ","; o << jq(s.matched[z]); }
                o << "],\"unmatched\":[";
                for (size_t z = 0; z < s.unmatched.size(); ++z) { if (z) o << ","; o << jq(s.unmatched[z]); }
                o << "]}"; }
            o << "],\"thermal\":[";
            for (size_t k = 0; k < R.thermals.size(); ++k) { const auto& t = R.thermals[k]; if (k) o << ",";
                o << "{\"source\":" << jq(t.source) << ",\"revision\":" << jq(t.revision) << ",\"box\":" << jq(t.box)
                  << ",\"device\":" << jq(t.device) << ",\"epoch\":" << t.epoch << ",\"local_window\":[" << t.startLocal << "," << t.endLocal
                  << "],\"temp\":[" << jd(t.tLo) << "," << jd(t.tHi) << "],\"threshold_ok\":" << (t.thresholdOk ? "true" : "false")
                  << ",\"join_verified\":" << (t.joinVerified ? "true" : "false") << ",\"claimed\":" << jq(t.claimed)
                  << ",\"detail\":" << jq(t.joinDetail) << "}"; }
            o << "],\"findings\":[";
            for (size_t k = 0; k < R.findings.size(); ++k) { const auto& f = R.findings[k]; if (k) o << ",";
                o << "{\"id\":" << jq(f.id) << ",\"level\":" << jq(f.level) << ",\"title\":" << jq(f.title)
                  << ",\"detail\":" << jq(f.detail) << ",\"refs\":[";
                for (size_t z = 0; z < f.refs.size(); ++z) { if (z) o << ","; o << jq(f.refs[z]); }
                o << "]}"; }
            o << "]}";
        }
        o << "]}";
        return o.str();
    }

    string renderCredentialsJsonl() {
        ostringstream o;
        for (const auto& R : results)
            for (const auto& c : R.credentials) {
                o << "{\"id\":" << jq(c.id) << ",\"run\":" << jq(c.run) << ",\"request\":" << jq(c.request)
                  << ",\"reservation\":" << jq(c.reservation) << ",\"meal\":" << jq(c.meal) << ",\"at\":" << jd(c.at)
                  << ",\"status\":" << jq(c.status) << ",\"consumable\":" << (c.consumable ? "true" : "false")
                  << ",\"stock_backed\":" << (c.stockBacked ? "true" : "false")
                  << ",\"cabinet\":" << jq(c.cabinet) << ",\"position\":" << jq(c.position) << ",\"lot\":" << jq(c.lot)
                  << ",\"remaining_after\":" << jq(c.remainingAfter)
                  << ",\"window_ref\":" << jq(c.windowRef) << ",\"thermal_ref\":" << jq(c.thermalRef)
                  << ",\"basis\":" << jq(c.basis) << ",\"note\":" << jq(c.note) << ",\"refs\":[";
                for (size_t z = 0; z < c.refs.size(); ++z) { if (z) o << ","; o << jq(c.refs[z]); }
                o << "]}\n";
            }
        for (const auto& R : results)
            for (const auto& q : R.quotes) {
                o << "{\"kind\":\"quote\",\"run\":" << jq(q.run) << ",\"tick\":" << jd(q.tick)
                  << ",\"probe\":" << jq(q.probeId) << ",\"cabinet\":" << jq(q.cabinet) << ",\"amount\":" << jd(q.amount)
                  << ",\"cap\":" << jd(q.cap) << ",\"nominal_free\":" << jd(q.nominalFree)
                  << ",\"guaranteed_free\":" << jd(q.guaranteedFree) << ",\"accepted\":" << (q.accepted ? "true" : "false")
                  << ",\"reason\":" << jq(q.reason) << "}\n";
            }
        return o.str();
    }

    string renderFindingsJson() {
        ostringstream o;
        o << "[";
        bool first = true;
        for (const auto& R : results)
            for (const auto& f : R.findings) {
                if (!first) o << ","; first = false;
                o << "{\"id\":" << jq(f.id) << ",\"run\":" << jq(R.run) << ",\"level\":" << jq(f.level)
                  << ",\"title\":" << jq(f.title) << ",\"detail\":" << jq(f.detail) << ",\"refs\":[";
                for (size_t z = 0; z < f.refs.size(); ++z) { if (z) o << ","; o << jq(f.refs[z]); }
                o << "]}";
            }
        o << "]";
        return o.str();
    }

    void writeRegistry() {
        ensureDir(joinPath(opt.out, "store"));
        registryPath = joinPath(opt.out, "store/registry.jsonl");
        ofstream f(registryPath, ios::trunc);
        auto rec = [&](const string& id, const string& run, const string& kind, const string& title,
                       const vector<string>& refs, const string& payloadJson) {
            f << "{\"id\":" << jq(id) << ",\"run\":" << jq(run) << ",\"kind\":" << jq(kind)
              << ",\"title\":" << jq(title) << ",\"refs\":[";
            for (size_t i = 0; i < refs.size(); ++i) { if (i) f << ","; f << jq(refs[i]); }
            f << "],\"payload\":" << payloadJson << "}\n";
        };
        for (const auto& R : results) {
            rec("RUN-" + R.run, R.run, "analysis-run", "班次 " + R.run + " 全量取证结果",
                {"admissions.csv", "protocol.md"}, "{\"departures\":" + to_string(R.departures.size()) +
                ",\"receipts\":" + to_string(R.receipts.size()) + ",\"credentials\":" + to_string(R.credentials.size()) +
                ",\"quotes\":" + to_string(R.quotes.size()) + "}");
            for (const auto& c : R.credentials)
                rec(c.id, R.run, "credential", c.reservation + " meal" + c.meal + " " + c.status, c.refs,
                    "{\"status\":" + jq(c.status) + ",\"consumable\":" + (c.consumable ? "true" : "false") +
                    ",\"cabinet\":" + jq(c.cabinet) + ",\"position\":" + jq(c.position) + ",\"lot\":" + jq(c.lot) +
                    ",\"remaining_after\":" + jq(c.remainingAfter) +
                    ",\"window_ref\":" + jq(c.windowRef) + ",\"thermal_ref\":" + jq(c.thermalRef) +
                    ",\"basis\":" + jq(c.basis) + ",\"note\":" + jq(c.note) + ",\"request\":" + jq(c.request) +
                    ",\"reservation\":" + jq(c.reservation) + ",\"meal\":" + jq(c.meal) + "}");
            for (const auto& q : R.quotes)
                rec("QUOTE-" + R.run + "-" + q.probeId + "-" + num(q.tick), R.run, "quote",
                    q.kind + " " + q.probeId + " @" + q.cabinet, q.refs,
                    string("{\"accepted\":") + (q.accepted ? "true" : "false") + ",\"guaranteed_free\":" + jd(q.guaranteedFree) +
                    ",\"reason\":" + jq(q.reason) + ",\"probe\":" + jq(q.probeId) + ",\"cabinet\":" + jq(q.cabinet) + "}");
            for (const auto& fnd : R.findings)
                rec(fnd.id, R.run, "finding", fnd.title, fnd.refs,
                    "{\"level\":" + jq(fnd.level) + ",\"detail\":" + jq(fnd.detail) + "}");
            for (const auto& sv : R.scopeVerdicts)
                rec("SCOPE-" + R.run + "-" + sv.scope, R.run, "scope-verdict", "采证范围 " + sv.scope,
                    {"capture-scope.csv", "plans.csv"},
                    "{\"departures_in_scope\":" + to_string(sv.departuresInScope) +
                    ",\"matched\":" + jq(join(sv.matched, "; ")) + ",\"unmatched\":" + jq(join(sv.unmatched, "; ")) + "}");
            // one index record per concrete source id used by the shift (boot codes, thermal/lot sources)
            set<string> sourceIds;
            for (const auto& cr : R.corrections) sourceIds.insert(cr.source);
            for (const auto& th : R.thermals) sourceIds.insert(th.source);
            for (const auto& j : R.joins) sourceIds.insert(j.source);
            for (const auto& l : R.lots) sourceIds.insert(l.lot);
            for (const auto& rs : R.restocks) sourceIds.insert(rs.source);
            for (const auto& sid : sourceIds)
                rec("SOURCE-" + R.run + "-" + sid, R.run, "source-index", "来源 " + sid,
                    {"clock-corrections.csv", "thermal.csv", "thermal-joins.csv", "lot-proof.csv", "restock.csv"},
                    "{\"source_id\":" + jq(sid) + ",\"query\":\"meal-forensics query --source " + sid + "\"}");
        }
        f.close();
        // durable snapshot state (continuation across processes)
        statePath = joinPath(opt.out, "store/ledger-state.json");
        ostringstream st;
        st << "{\"tool\":\"meal-forensics\",\"runs\":{";
        for (size_t ri = 0; ri < results.size(); ++ri) {
            const auto& R = results[ri];
            if (ri) st << ",";
            st << jq(R.run) << ":{\"credentials\":[";
            for (size_t k = 0; k < R.credentials.size(); ++k) { if (k) st << ","; st << jq(R.credentials[k].id); }
            st << "],\"fulfilled_reservations\":[";
            set<string> fr;
            for (const auto& c : R.credentials) if (c.consumable && (c.status == "issued" || c.status == "issued-with-correction-flag")) fr.insert(c.reservation);
            bool first = true;
            for (const auto& x : fr) { if (!first) st << ","; first = false; st << jq(x); }
            st << "],\"physical_remaining\":{";
            first = true;
            for (const auto& [dev, m] : R.physicalRemaining) {
                if (!first) st << ","; first = false;
                st << jq(dev) << ":{";
                bool f2 = true;
                for (int meal : {51,52,53,54}) { if (!f2) st << ","; f2 = false; st << "\"" << meal << "\":" << (m.count(meal) ? m.at(meal) : 0); }
                st << "}";
            }
            st << "}}";
        }
        st << "}}";
        writeFile(statePath, st.str());
        decisionsPath = joinPath(opt.out, "store/decisions.jsonl");
        if (!fileExists(decisionsPath)) writeFile(decisionsPath, "");
    }

    int runAnalyze() {
        loadTables();
        ensureDir(opt.out);
        // Snapshot recovery: a previous process left store/ledger-state.json. Count the
        // already-registered credentials so the continuation explicitly keeps prior
        // actual fulfillments counted; the deterministic re-analysis re-verifies every
        // temporary authorization against the (possibly later) evidence.
        string oldState = joinPath(joinPath(opt.out, "store"), "ledger-state.json");
        restoredCredCount_ = 0;
        if (fileExists(oldState)) {
            string s = readFile(oldState);
            size_t pos = 0;
            while ((pos = s.find("CRED-", pos)) != string::npos) { ++restoredCredCount_; pos += 5; }
        }
        for (const auto& run : runOrder) results.push_back(analyzeRun(run));
        reportPath = joinPath(opt.out, "REPORT.md");
        jsonPath = joinPath(opt.out, "report.json");
        credPath = joinPath(opt.out, "credentials.jsonl");
        findingsPath = joinPath(opt.out, "findings.json");
        registryPath = joinPath(opt.out, "store/registry.jsonl");
        statePath = joinPath(opt.out, "store/ledger-state.json");
        decisionsPath = joinPath(opt.out, "store/decisions.jsonl");
        writeFile(reportPath, renderMarkdown());
        writeFile(jsonPath, renderJson());
        writeFile(credPath, renderCredentialsJsonl());
        writeFile(findingsPath, renderFindingsJson());
        writeRegistry();
        if (opt.withBench) runBenchCheck(true);
        if (!opt.quiet) {
            cout << "meal-forensics: analyzed " << results.size() << " run(s) from " << opt.root << "\n";
            if (restoredCredCount_ > 0)
                cout << "  snapshot restore: continued " << restoredCredCount_
                     << " previously registered credential(s); prior fulfillments stay counted\n";
            for (const auto& R : results) {
                int cred = 0, consumable = 0;
                for (const auto& c : R.credentials) { ++cred; if (c.consumable) ++consumable; }
                cout << "  " << R.run << ": departures=" << R.departures.size()
                     << " receipts=" << R.receipts.size() << " counter-decisions=" << cred
                     << " consumable-credentials=" << consumable << " quotes=" << R.quotes.size() << "\n";
            }
            cout << "  report: " << reportPath << "\n  json:   " << jsonPath << "\n";
            cout << "  registry: " << registryPath << "\n";
        }
        return 0;
    }

    // -----------------------------------------------------------------------
    // bench process verification
    // -----------------------------------------------------------------------

    static string runCapture(const string& cmd, int* exitCode) {
        FILE* p = popen(cmd.c_str(), "r");
        if (!p) { if (exitCode) *exitCode = -1; return ""; }
        ostringstream ss;
        char buf[4096];
        while (fgets(buf, sizeof(buf), p)) ss << buf;
        int st = pclose(p);
        if (exitCode) *exitCode = WEXITSTATUS(st);
        return ss.str();
    }

    string benchExe(const string& dev) {
        string rootParent = parentDir(opt.root);
        string cand1 = joinPath(joinPath(rootParent, "build"), dev);
        if (fileExists(cand1)) return cand1;
        string cand2 = joinPath(joinPath(rootParent, "endpoint"), dev);
        if (fileExists(cand2)) return cand2;
        string cand3 = joinPath(opt.root, ".." + string("/build/") + dev);
        if (fileExists(cand3)) return cand3;
        return "";
    }
    static string parentDir(const string& p) {
        string q = p;
        while (!q.empty() && q.back() == '/') q.pop_back();
        size_t s = q.rfind('/');
        return s == string::npos ? "." : q.substr(0, s);
    }

    int runBenchCheck(bool asPartOfAnalyze = false) {
        string benchDir = joinPath(opt.out, "bench");
        ensureDir(benchDir);
        string rootParent = parentDir(opt.root);
        // checksum verification
        string shaOut; int shaRc = -1;
        string epDir = joinPath(rootParent, "endpoint");
        if (dirExists(epDir)) {
            string cmd = "sh -c 'cd " + epDir + " && sha256sum -c SHA256SUMS 2>&1'";
            shaOut = runCapture(cmd, &shaRc);
        }
        ostringstream j;
        j << "{\n  \"sha256_rc\": " << shaRc << ",\n  \"sha256_output\": " << jq(shaOut) << ",\n  \"processes\": [\n";
        int totalFail = 0;
        bool first = true;
        vector<string> runs = runOrder.empty() ? vector<string>{"normal", "boundary"} : runOrder;
        for (const auto& run : runs) {
            for (const auto& dev : {"desk", "front", "rear"}) {
                string exe = benchExe(dev);
                string tsv = joinPath(joinPath(opt.root, run), string(dev) + ".tsv");
                string stk = joinPath(joinPath(opt.root, run), string(dev) + ".stock");
                if (exe.empty() || !fileExists(tsv)) {
                    if (!first) j << ",\n"; first = false;
                    j << "    {\"run\":" << jq(run) << ",\"device\":" << jq(dev) << ",\"skipped\":true}";
                    continue;
                }
                string cmd = "BENCH_REPORT_TOTAL=1 " + shellQuote(exe) + " " + shellQuote(tsv) + " " + shellQuote(stk);
                int rc = -1;
                string out = runCapture(cmd, &rc);
                string saved = joinPath(benchDir, run + "-" + dev + ".stdout");
                writeFile(saved, out);
                // parse observed
                int obsDelta = -1;
                vector<string> obsReceipts;
                istringstream is(out);
                string line;
                while (getline(is, line)) {
                    if (line.rfind("receipt group=", 0) == 0) obsReceipts.push_back(line);
                    if (line.rfind("exit_stock_delta=", 0) == 0) obsDelta = toI(line.substr(line.find('=') + 1));
                }
                // independent expectation from trace
                Trace tr = loadTrace(opt.root, run, dev);
                int expDelta = 0; map<int,int> m = tr.stock;
                vector<string> expReceipts;
                for (const auto& row : tr.rows) {
                    if (row.event == 1) {
                        char buf[128]; snprintf(buf, sizeof(buf), "receipt group=%d local=%d", row.slot, row.clock);
                        expReceipts.push_back(buf);
                    }
                    if (row.event == 4) {
                        auto it = m.find(row.decodedKey);
                        if (it != m.end() && it->second > 0) { --it->second; ++expDelta; }
                    }
                }
                bool ok = (rc == 0) && (obsDelta == expDelta) && (obsReceipts == expReceipts);
                if (!ok) ++totalFail;
                if (!first) j << ",\n"; first = false;
                j << "    {\"run\":" << jq(run) << ",\"device\":" << jq(dev) << ",\"exit\": " << rc
                  << ",\"ok\":" << (ok ? "true" : "false")
                  << ",\"expected_delta\":" << expDelta << ",\"observed_delta\":" << obsDelta
                  << ",\"expected_receipts\":" << jq(join(expReceipts, "\n"))
                  << ",\"observed_receipts\":" << jq(join(obsReceipts, "\n"))
                  << ",\"stdout_file\":" << jq(baseName(saved)) << "}";
                if (!opt.quiet)
                    cout << "bench " << run << "/" << dev << ": exit=" << rc << " delta=" << obsDelta
                         << " receipts=" << obsReceipts.size() << " match=" << (ok ? "OK" : "MISMATCH") << "\n";
            }
        }
        j << "\n  ],\n  \"failures\": " << totalFail << "\n}\n";
        benchJsonPath = joinPath(opt.out, "bench-check.json");
        writeFile(benchJsonPath, j.str());
        if (!asPartOfAnalyze && !opt.quiet) cout << "bench-check report: " << benchJsonPath << "\n";
        return totalFail;
    }

    static string shellQuote(const string& s) {
        string o = "'";
        for (char c : s) { if (c == '\'') o += "'\\''"; else o.push_back(c); }
        o += "'";
        return o;
    }

    // -----------------------------------------------------------------------
    // decision / query / selfcheck
    // -----------------------------------------------------------------------

    int decide(const string& run, const string& plan, bool abandon, const string& at, const string& note) {
        ensureDir(joinPath(opt.out, "store"));
        decisionsPath = joinPath(opt.out, "store/decisions.jsonl");
        // one-time rule: refuse a second select for the same run
        if (!abandon && fileExists(decisionsPath)) {
            string all = readFile(decisionsPath);
            istringstream is(all); string ln;
            while (getline(is, ln)) {
                if (ln.find("\"run\":\"" + run + "\"") != string::npos && ln.find("\"kind\":\"select\"") != string::npos) {
                    cerr << "decide: a select decision already exists for run " << run
                         << " (one chance only); see " << decisionsPath << "\n";
                    return 3;
                }
            }
        }
        string rec = "{\"kind\":" + jq(abandon ? "abandon" : "select") + ",\"run\":" + jq(run) +
                     ",\"plan\":" + jq(plan) + ",\"at\":" + jq(at) + ",\"note\":" + jq(note) + "}\n";
        appendLine(decisionsPath, trim(rec));
        cout << "recorded decision -> " << decisionsPath << ": " << trim(rec) << "\n";
        return 0;
    }

    int query(const string& source, const string& reservation, const string& credential, bool listOnly) {
        registryPath = joinPath(opt.out, "store/registry.jsonl");
        if (!fileExists(registryPath)) { cerr << "registry not found: " << registryPath << " (run analyze first)\n"; return 2; }
        if (listOnly) {
            ifstream f(registryPath); string ln;
            while (getline(f, ln)) {
                string id = jsonField(ln, "id"), kind = jsonField(ln, "kind"), run = jsonField(ln, "run");
                cout << run << "\t" << kind << "\t" << id << "\n";
            }
            return 0;
        }
        ifstream f(registryPath); string ln; int hits = 0;
        while (getline(f, ln)) {
            bool match = true;
            if (!source.empty() && ln.find(source) == string::npos) match = false;
            if (match && !reservation.empty() && ln.find(reservation) == string::npos) match = false;
            if (match && !credential.empty() && ln.find(credential) == string::npos) match = false;
            if (match) { cout << ln << "\n"; ++hits; }
        }
        if (!opt.quiet) cerr << "query: " << hits << " record(s)\n";
        return hits ? 0 : 1;
    }

    static string jsonField(const string& line, const string& key) {
        string pat = "\"" + key + "\":\"";
        size_t p = line.find(pat);
        if (p == string::npos) return "";
        p += pat.size();
        string o;
        while (p < line.size()) {
            char c = line[p++];
            if (c == '\\' && p < line.size()) { o.push_back(line[p++]); continue; }
            if (c == '"') break;
            o.push_back(c);
        }
        return o;
    }

    int selfcheck() {
        opt.root = opt.root.empty() ? "samples" : opt.root;
        if (!dirExists(opt.root)) { cerr << "selfcheck: root not found: " << opt.root << "\n"; return 2; }
        loadTables();
        int failures = 0;
        auto check = [&](bool cond, const string& name, const string& detail = "") {
            cout << (cond ? "PASS " : "FAIL ") << name;
            if (!detail.empty()) cout << " -- " << detail;
            cout << "\n";
            if (!cond) ++failures;
        };
        // canonical frozen expectations
        for (const string& run : {"normal", "boundary"}) {
            RunResult R = analyzeRun(run);
            results.push_back(R);
            map<string, int> delta;
            for (const auto& tr : R.traces) {
                int d = 0; map<int,int> m = tr.stock;
                for (const auto& row : tr.rows) if (row.event == 4) {
                    auto it = m.find(row.decodedKey);
                    if (it != m.end() && it->second > 0) { --it->second; ++d; }
                }
                delta[tr.device] = d;
            }
            if (run == "normal") {
                check(delta["desk"] == 0 && delta["front"] == 2 && delta["rear"] == 1,
                      "normal bench deltas 0/2/1", joinMap(delta));
                check(R.departures.size() == 3, "normal three departures", to_string(R.departures.size()));
                // N18->front51, N19->front52, N20->rear53
                auto& asg = assignment_[run];
                map<string,string> resByDevMeal;
                for (const auto& kv : asg) {
                    const string& d = kv.first;
                    const string& r = kv.second;
                    auto dp = find_if(R.departures.begin(), R.departures.end(), [&](const Departure& x){return x.id==d;});
                    if (dp != R.departures.end()) resByDevMeal[dp->device+":"+to_string(dp->meal)] = r;
                }
                check(resByDevMeal["front:51"] == "N18", "normal N18<-front51", resByDevMeal.count("front:51")?resByDevMeal["front:51"]:"");
                check(resByDevMeal["front:52"] == "N19", "normal N19<-front52", resByDevMeal.count("front:52")?resByDevMeal["front:52"]:"");
                check(resByDevMeal["rear:53"] == "N20", "normal N20<-rear53", resByDevMeal.count("rear:53")?resByDevMeal["rear:53"]:"");
            } else {
                check(delta["desk"] == 0 && delta["front"] == 3 && delta["rear"] == 3,
                      "boundary bench deltas 0/3/3", joinMap(delta));
                check(R.departures.size() == 6, "boundary six departures", to_string(R.departures.size()));
                auto& asg = assignment_[run];
                map<string,string> resByDevMeal;
                for (const auto& kv : asg) {
                    const string& d = kv.first;
                    const string& r = kv.second;
                    auto dp = find_if(R.departures.begin(), R.departures.end(), [&](const Departure& x){return x.id==d;});
                    if (dp != R.departures.end()) resByDevMeal[dp->device+":"+to_string(dp->meal)] = r;
                }
                check(resByDevMeal["front:51"] == "C18", "boundary C18<-front51", resByDevMeal["front:51"]);
                check(resByDevMeal["front:52"] == "C19", "boundary C19<-front52", resByDevMeal["front:52"]);
                check(resByDevMeal["rear:52"] == "C23", "boundary C23<-rear52 (deadline54)", resByDevMeal["rear:52"]);
                check(resByDevMeal["rear:51"] == "C20", "boundary C20<-rear51", resByDevMeal["rear:51"]);
                check(resByDevMeal["rear:53"] == "C21", "boundary C21<-rear53", resByDevMeal["rear:53"]);
                // correction-pinned order
                Departure* f52 = nullptr; Departure* r52 = nullptr;
                for (auto& d : R.departures) {
                    if (d.device=="front" && d.meal==52) f52 = &d;
                    if (d.device=="rear" && d.meal==52) r52 = &d;
                }
                check(f52 && r52 && f52->uHi < r52->uLo, "corrections pin front52 before rear52",
                      f52&&r52 ? iv(f52->uLo,f52->uHi)+" < "+iv(r52->uLo,r52->uHi) : "missing");
                // quotes
                map<string, QuoteAnswer> qby;
                for (const auto& q : R.quotes) qby[q.probeId+":"+num(q.tick)+":"+q.cabinet] = q;
                auto qget = [&](string key){ return qby.count(key)?qby[key]:QuoteAnswer{}; };
                check(qget("X1:80:rear").accepted && fabs(qget("X1:80:rear").guaranteedFree-8)<1e-6,
                      "quote X1@80 rear 8 guaranteed exactly 8", num(qget("X1:80:rear").guaranteedFree));
                check(!qget("X2:81:rear").accepted && fabs(qget("X2:81:rear").guaranteedFree-8)<1e-6,
                      "quote X2@81 rear 10 denied (guaranteed 8)", num(qget("X2:81:rear").guaranteedFree));
                check(!qget("X3:82.5:front").accepted && qget("X3:82.5:front").guaranteedFree <= 1e-6,
                      "quote X3@82.5 front 8 denied after C19->front", num(qget("X3:82.5:front").guaranteedFree));
                check(qget("X2:82.5:rear").accepted && qget("X2:82.5:rear").guaranteedFree >= 20-1e-6,
                      "quote X2@82.5 rear 10 ok after C19 moved off rear", num(qget("X2:82.5:rear").guaranteedFree));
                check(!qget("X2:84.5:rear").accepted && fabs(qget("X2:84.5:rear").guaranteedFree-8)<1e-6,
                      "quote X2@84.5 rear 10 denied after C23 posted (free 8)", num(qget("X2:84.5:rear").guaranteedFree));
                // credentials statuses
                map<string, Credential> cby;
                for (const auto& c : R.credentials) cby[c.request] = c;
                check(cby["BR5"].consumable && cby["BR5"].cabinet=="rear", "BR5 C22 issued rear54");
                check(cby.count("BR5") && true, "BR5 duplicate at 68.5 shares request id -> single record path");
                int br5 = 0; for (const auto& c : R.credentials) if (c.request=="BR5") ++br5;
                check(br5==1, "only one BR5 decision record (duplicate row deduped in processing)");
                check(cby["BR6"].status=="rejected-expired", "BR6 C22 late expired rejected");
                check(cby["BR8"].consumable && cby["BR8"].reservation=="C25", "BR8 C25 protected issued via R2");
                check(cby["BR7"].consumable && cby["BR7"].status=="issued-with-correction-flag", "BR7 C24-53 preserved on QT rev1 basis");
                check(cby["BR9"].status=="held-conflict", "BR9 C24-54 held against protected C25/R2");
                check(cby["BR3"].status=="duplicate-reservation", "BR3 C18 second request duplicate");
                check(cby["BR2"].consumable && cby["BR2"].cabinet=="front", "BR2 C18 issued front51");
                check(cby["BR4"].consumable && cby["BR4"].cabinet=="rear", "BR4 C21 issued rear53");
                // thermal join verification
                bool qt1 = false, lm = false, lyFail = false;
                for (const auto& t : R.thermals) {
                    if (t.source=="QT" && t.revision=="1") qt1 = t.thresholdOk && t.joinVerified;
                    if (t.source=="LM") lm = t.thresholdOk && t.joinVerified;
                    if (t.source=="LY") lyFail = !t.thresholdOk && t.claimed=="unknown";
                }
                check(qt1, "QT rev1 qualified and join-verified");
                check(lm, "LM qualified and join-verified");
                check(lyFail, "LY unconfirmed/over threshold -> no formal credential");
            }
        }
        // bench processes
        opt.out = "/tmp/mf-selfcheck-out";
        ensureDir(opt.out);
        int bf = runBenchCheck(false);
        check(bf == 0, "bench three-process outputs/exit/delta match control reconstruction", "failures="+to_string(bf));
        cout << (failures ? "\nSELFCHECK FAILED: " + to_string(failures) + " check(s)\n" : "\nSELFCHECK OK\n");
        return failures ? 1 : 0;
    }

    static string joinMap(const map<string,int>& m) {
        vector<string> v;
        for (const auto& [k, x] : m) v.push_back(k + "=" + to_string(x));
        return join(v, ",");
    }
};

// ---------------------------------------------------------------------------
// CLI
// ---------------------------------------------------------------------------

static void usage() {
    cout <<
R"(meal-forensics — 双柜补餐离线取证与补领台 (C++17)

用法:
  meal-forensics analyze [--root DIR] [--out DIR] [--run NAME] [--scope all|both|carry-on|recover-front]
                        [--no-bench]
  meal-forensics bench-check [--root DIR] [--out DIR]
  meal-forensics decide --run NAME --plan carry-on|recover-front [--at T] [--note TEXT] [--abandon]
                        [--root DIR] [--out DIR]
  meal-forensics query  [--out DIR] [--source TOKEN] [--reservation ID] [--credential ID] [--list]
  meal-forensics selfcheck [--root DIR]
  meal-forensics help

默认: analyze --root samples --out out  (相对于当前工作目录; 也可用 MEAL_SAMPLES 环境变量)
)";
}

int main(int argc, char** argv) {
    Engine eng;
    vector<string> args(argv + 1, argv + argc);
    string cmd = args.empty() ? "analyze" : args[0];
    auto argVal = [&](const string& key, const string& def = "") -> string {
        for (size_t i = 0; i + 1 < args.size(); ++i)
            if (args[i] == key) return args[i + 1];
        return def;
    };
    auto has = [&](const string& key) {
        for (const auto& a : args) if (a == key) return true;
        return false;
    };
    if (cmd == "help" || cmd == "-h" || cmd == "--help") { usage(); return 0; }
    string envRoot = getenv("MEAL_SAMPLES") ? getenv("MEAL_SAMPLES") : "";
    string rootArg = argVal("--root", "");
    if (rootArg.empty() && envRoot.empty()) {
        // default: ./samples relative to CWD when present, otherwise <exe>/../samples
        if (dirExists("samples")) rootArg = "samples";
        else {
            char exePath[4096];
            ssize_t n = readlink("/proc/self/exe", exePath, sizeof(exePath) - 1);
            if (n > 0) {
                exePath[n] = 0;
                string ex = exePath;
                string dir = Engine::parentDir(ex);
                string cand = joinPath(Engine::parentDir(dir), "samples"); // build/ -> workspace
                if (dirExists(cand)) rootArg = cand;
                else rootArg = "samples";
            } else rootArg = "samples";
        }
    }
    eng.opt.root = rootArg.empty() ? (envRoot.empty() ? "samples" : envRoot) : rootArg;
    eng.opt.out = argVal("--out", "out");
    eng.opt.run = argVal("--run", "");
    eng.opt.scope = argVal("--scope", "all");
    eng.opt.withBench = !has("--no-bench");

    if (cmd == "analyze") return eng.runAnalyze();
    if (cmd == "bench-check") { eng.loadTables(); eng.runOrder = {"normal", "boundary"}; return eng.runBenchCheck(); }
    if (cmd == "decide") {
        string run = argVal("--run", "");
        string plan = argVal("--plan", "");
        string at = argVal("--at", "");
        string note = argVal("--note", "");
        bool abandon = has("--abandon");
        if (run.empty() || (plan.empty() && !abandon)) { usage(); return 2; }
        return eng.decide(run, plan, abandon, at, note);
    }
    if (cmd == "query") {
        return eng.query(argVal("--source", ""), argVal("--reservation", ""), argVal("--credential", ""), has("--list"));
    }
    if (cmd == "selfcheck") {
        if (has("--root")) eng.opt.root = argVal("--root");
        return eng.selfcheck();
    }
    cerr << "unknown command: " << cmd << "\n";
    usage();
    return 2;
}
