#include "lab.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <format>
#include <iostream>
#include <numeric>
#include <random>
#include <sstream>
#include <map>
namespace spiralwake
{
namespace
{
using json = nlohmann::json;
struct Result
{
    fs::path path;
    json params, scene;
    std::string key, group;
    unsigned seed{};
    std::vector<std::vector<float>> series;
    float peak = unavailable, peakAt = unavailable, area{}, minDistance = INFINITY, periTime{}, largestDrift{};
    float value(int metric) const
    {
        if (metric == 0)
            return peak;
        if (metric == 1)
            return area;
        return series.back()[metric == 2 ? 5 : metric == 3 ? 8 : 7];
    }
};
std::string quote(std::string s)
{
    std::string out = "\"";
    for (char c : s)
        out += c == '"' ? "\"\"" : std::string(1, c);
    return out + '"';
}
Result load(const fs::path& dir, std::string key)
{
    Result r;
    r.path = dir;
    r.key = key;
    auto m = json::parse(readText(dir / "manifest.json"));
    r.params = m.at("parameters");
    r.scene = m.at("scene").at("scene");
    r.seed = r.scene.at("seed").get<unsigned>();
    auto g = r.params;
    g.erase("seed");
    r.group = g.dump();
    std::istringstream in(readText(dir / "measurements.csv"));
    std::string line;
    std::getline(in, line);
    while (std::getline(in, line))
    {
        std::istringstream row(line);
        std::vector<float> v;
        std::string cell;
        while (std::getline(row, cell, ','))
            v.push_back(std::stof(cell));
        if (v.size() < 26)
            throw std::runtime_error("Invalid measurements table");
        if (std::isfinite(v[3]) && (!std::isfinite(r.peak) || v[3] > r.peak))
        {
            r.peak = v[3];
            r.peakAt = v[0];
        }
        if (v[15] < r.minDistance)
        {
            r.minDistance = v[15];
            r.periTime = v[0];
        }
        r.largestDrift = std::max(r.largestDrift, std::abs(v[1]));
        if (!r.series.empty())
        {
            auto& last = r.series.back();
            r.area += (v[0] - last[0]) * (v[3] + last[3]) * .5f;
        }
        r.series.push_back(std::move(v));
    }
    if (r.series.empty())
        throw std::runtime_error("No observations");
    // Conservation may have been sampled more often than disk structure.
    if (fs::exists(dir / "conservation.csv"))
    {
        std::istringstream health(readText(dir / "conservation.csv"));
        std::getline(health, line);
        while (std::getline(health, line))
        {
            auto comma = line.find(',');
            if (comma == std::string::npos)
                throw std::runtime_error("Invalid conservation table");
            r.largestDrift = std::max(r.largestDrift, std::abs(std::stof(line.substr(comma + 1))));
        }
    }
    return r;
}
float percentile(std::vector<float> v, float p)
{
    std::ranges::sort(v);
    float pos = (v.size() - 1) * p;
    size_t i = size_t(pos);
    return std::lerp(v[i], v[std::min(i + 1, v.size() - 1)], pos - i);
}
void summarize(std::ostringstream& out, const std::string& group, const char* metric, std::vector<float> v)
{
    std::erase_if(v, [](float a) { return !std::isfinite(a); });
    if (v.empty())
        return;
    std::mt19937 rng(2003);
    std::uniform_int_distribution<size_t> sample(0, v.size() - 1);
    float mean = std::reduce(v.begin(), v.end(), 0.f) / v.size();
    out << quote(group) << ',' << metric << ',' << v.size() << ',' << mean << ',' << percentile(v, .5f) << ','
        << percentile(v, .1f) << ',' << percentile(v, .9f);
    if (v.size() > 1)
    {
        std::vector<float> means(2000);
        for (float& x : means)
        {
            for (size_t j = 0; j < v.size(); j++)
                x += v[sample(rng)];
            x /= v.size();
        }
        out << ',' << percentile(means, .025f) << ',' << percentile(means, .975f);
    }
    else
        out << ",,";
    out << '\n';
}
// Nearest snapshot in an independent realization. Match measured quantities only.
void infer(const std::vector<Result>& rows, const fs::path& root)
{
    std::ostringstream o;
    o << "case,true_time_Myr,nearest,estimated_time_Myr,distance,true_ratio,estimated_ratio,true_peri,"
         "estimated_peri,true_inclination,estimated_inclination,second_distance\n";
    int matches = 0;
    for (auto& t : rows)
    {
        if (!t.params.contains("pericenter") || !t.params.contains("inclination") ||
            !t.params.contains("ratio"))
            continue;
        for (size_t j = 10; j < t.series.size(); j += 10)
        {
            auto& v = t.series[j];
            float best = INFINITY, second = INFINITY, time = 0;
            const Result* nearest = nullptr;
            for (auto& train : rows)
                if (train.seed != t.seed && train.params.contains("inclination") &&
                    train.params.contains("pericenter") && train.params.contains("ratio"))
                {
                    float perCase = INFINITY, at = 0;
                    for (auto& w : train.series)
                    {
                        float d = 0;
                        for (auto [col, scale] :
                             {std::pair{3, .2f}, {5, 20.f}, {6, 20.f}, {7, .1f}, {8, 1.f}, {10, .2f}})
                        {
                            float z = (w[col] - v[col]) / scale;
                            d += z * z;
                        }
                        if (d < perCase)
                        {
                            perCase = d;
                            at = w[0];
                        }
                    }
                    if (perCase < best)
                    {
                        second = best;
                        best = perCase;
                        time = at;
                        nearest = &train;
                    }
                    else
                        second = std::min(second, perCase);
                }
            if (nearest)
            {
                o << t.key << ',' << v[0] << ',' << nearest->key << ',' << time << ',' << std::sqrt(best);
                for (auto k : {"ratio", "pericenter", "inclination"})
                    o << ',' << t.params.at(k) << ',' << nearest->params.at(k);
                o << ',' << std::sqrt(second) << '\n';
                matches++;
            }
        }
    }
    if (matches)
        atomicText(root / "reconstruction.csv", o.str());
}
void divergence(const std::vector<Result>& runs, const fs::path& root)
{
    if (runs.empty() || !runs.front().params.contains("perturb"))
        return;
    std::ostringstream o;
    o << "case,reference,time_Myr,rms_separation_kpc,max_separation_kpc,delta_outer_A2\n";
    for (size_t i = 1; i < runs.size(); i++)
    {
        auto& test = runs[i];
        auto it = std::find_if(runs.begin(), runs.end(), [&](const Result& a) {
            return a.seed == test.seed && a.scene["theta"] == test.scene["theta"] && a.scene["perturb"] == 0;
        });
        if (it == runs.end() || &*it == &test)
            continue;
        for (auto& row : test.series)
        {
            auto path =
                std::format("frame-{:09}.swr", int(std::round(row[0] / test.scene.at("dt").get<float>())));
            if (!fs::exists(test.path / path) || !fs::exists(it->path / path))
                continue;
            auto a = readReplay(test.path / path), b = readReplay(it->path / path);
            if (a.tracks.size() != b.tracks.size())
                continue;
            float max = 0;
            double sum = 0;
            for (size_t k = 0; k < a.tracks.size(); k++)
            {
                if (a.tracks[k].id != b.tracks[k].id)
                    throw std::runtime_error("Particle identity mismatch");
                auto p = a.tracks[k].p, q = b.tracks[k].p;
                float d = std::hypot(p.x - q.x, p.y - q.y, p.z - q.z);
                sum += d * d;
                max = std::max(max, d);
            }
            auto r = std::ranges::find_if(it->series, [&](auto& x) { return x[0] == row[0]; });
            if (r != it->series.end())
                o << test.key << ',' << it->key << ',' << a.time << ',' << std::sqrt(sum / a.tracks.size())
                  << ',' << max << ',' << row[3] - (*r)[3] << '\n';
        }
    }
    atomicText(root / "divergence.csv", o.str());
}
} // namespace
void report(const std::vector<fs::path>& roots)
{
    std::vector<Result> runs;
    auto& root = roots.at(0);
    for (size_t i = 0; i < roots.size(); i++)
    {
        auto& folder = roots[i];
        std::string tag = std::to_string(i + 1) + "/";
        if (fs::exists(folder / "measurements.csv"))
            runs.push_back(load(folder, tag + "run"));
        else
            for (auto& entry : fs::directory_iterator(folder))
            {
                auto d = entry.path();
                auto name = d.filename().string();
                if (name.starts_with("run-") && fs::exists(d / "complete.json"))
                    runs.push_back(load(d, tag + name));
            }
    }
    if (runs.empty())
        throw std::runtime_error("No completed results");
    std::ranges::sort(runs, {}, &Result::key);
    std::ostringstream out, stats, paired, convergence;
    convergence << "run,reference,parameter,value,reference_value,delta_peak_A2,delta_local_kms,delta_dRg_kpc,"
                   "delta_height_kpc\n";
    out << "run,seed,peak_A2,peak_Myr,integral_A2_Myr,local_kms,mean_abs_dRg_kpc,thickness_kpc,closest_kpc,"
           "closest_Myr,max_abs_relative_dE,parameters\n";
    stats << "group,metric,realizations,mean,median,p10,p90,bootstrap_lower_95,bootstrap_upper_95\n";
    paired << "run,control,delta_peak_A2,delta_integral_A2_Myr,delta_local_kms,delta_migration_kpc,delta_"
              "thickness_kpc\n";
    std::map<std::string, std::map<unsigned, std::array<float, 5>>> groups;
    json plotted = json::array();
    for (auto& run : runs)
    {
        out << run.key << ',' << run.seed << ',' << run.peak << ',' << run.peakAt << ',' << run.area << ','
            << run.value(2) << ',' << run.value(3) << ',' << run.value(4) << ',';
        if (std::isfinite(run.minDistance))
            out << run.minDistance << ',' << run.periTime;
        else
            out << ',';
        out << ',' << run.largestDrift << ',' << quote(run.group) << '\n';
        auto& values = groups[run.group][run.seed];
        for (int k = 0; k < 5; k++)
            values[k] = run.value(k);
        for (auto& ref : runs)
        {
            if (run.seed != ref.seed || run.scene["groups"].size() < 2 || ref.scene["groups"].size() != 1 ||
                ref.scene["groups"][0] != run.scene["groups"][0] || ref.scene["live"] != run.scene["live"] ||
                ref.scene["dt"] != run.scene["dt"] || ref.scene["epsilon"] != run.scene["epsilon"] ||
                ref.scene["theta"] != run.scene["theta"] || run.series.back()[0] != ref.series.back()[0])
                continue;
            paired << run.key << ',' << ref.key;
            for (int k = 0; k < 5; k++)
            {
                auto d = run.value(k) - ref.value(k);
                paired << ',' << d;
                groups["paired " + run.group][run.seed][k] = d;
            }
            paired << '\n';
            break;
        }
        // Only pair cases differing in one resolution parameter. Keep physical inputs and seed fixed.
        for (auto dim : {"count", "dark", "dt", "theta", "epsilon"})
        {
            if (!run.params.contains(dim))
                continue;
            auto key = run.params;
            key.erase(dim);
            const Result* reference = &run;
            const bool larger = dim == std::string_view("count") || dim == std::string_view("dark");
            for (const auto& test : runs)
            {
                if (!test.params.contains(dim) || test.seed != run.seed ||
                    test.series.back()[0] != run.series.back()[0])
                    continue;
                auto candidate = test.params;
                candidate.erase(dim);
                if (candidate != key)
                    continue;
                if (larger ? test.params[dim] > reference->params[dim]
                           : test.params[dim] < reference->params[dim])
                    reference = &test;
            }
            if (reference != &run)
            {
                convergence << run.key << ',' << reference->key << ',' << dim << ',' << run.params[dim] << ','
                            << reference->params[dim];
                for (int i : {0, 2, 3, 4})
                    convergence << ',' << run.value(i) - reference->value(i);
                convergence << '\n';
            }
        }
        json points = json::array();
        for (auto& x : run.series)
            points.push_back({x[0], x[3], x[5], x[8], x[7], x[6], x[1]});
        plotted.push_back({{"id", run.key},
                           {"name", run.scene["name"]},
                           {"args", run.params},
                           {"points", points},
                           {"peak", run.peak}});
    }
    for (auto& [group, seeds] : groups)
    {
        int k = 0;
        for (auto name : {"peak_A2", "integral_A2_Myr", "local_kms", "migration_kpc", "height_kpc"})
        {
            std::vector<float> values;
            for (auto& pair : seeds)
                values.push_back(pair.second[k]);
            summarize(stats, group, name, values);
            ++k;
        }
    }
    auto prefix = roots.size() == 1 ? std::string() : "comparison-";
    atomicText(root / (prefix + "summary.csv"), out.str());
    atomicText(root / (prefix + "statistics.csv"), stats.str());
    atomicText(root / (prefix + "paired.csv"), paired.str());
    atomicText(root / (prefix + "convergence.csv"), convergence.str());
    if (roots.size() == 1)
    {
        infer(runs, root);
        divergence(runs, root);
    }
    std::string data = plotted.dump(-1, ' ', true);
    for (size_t i = 0; (i = data.find('<', i)) != std::string::npos; ++i)
        data.replace(i, 1, "\\u003c");
    std::string page = R"html(<!doctype html><meta charset=utf-8><title>SpiralWake — Experiment results</title>
<style>body{background:#080e18;color:#d7e5f1;max-width:1080px;margin:4% auto;font:16px system-ui;padding:1rem}h1{color:#61d9df;font-size:19px;letter-spacing:3px}p{color:#a4b6cb}select,button{background:#1e3044;color:white;padding:.6em;border:0;margin:4px}canvas{background:#0e1825;width:100%}table{width:100%;font:14px system-ui;border-collapse:collapse}td,th{padding:.65em;text-align:left;border-bottom:1px solid #27364b}tr:hover{background:#1c2e43}th{color:#f4b36d}label{margin-left:1em}</style>
<h1>SPIRALWAKE &nbsp; / &nbsp; RESEARCH</h1><h2 id="headline"></h2>
<select id="metric"></select><button id="all">Show all runs</button><label>Click a row to isolate a run. Shift-click to compare.</label>
<canvas id="plot" width="1200" height="480"></canvas><p>Time in millions of years. Gaps indicate unavailable measurements. Guiding radii assume near-circular orbits.</p>
<section id="response" hidden><h2>Parameter response</h2>
<select id="horizontal"></select><select id="vertical"></select><select id="effect"><option>Peak A2</option><option>Final dispersion</option><option>Final |ΔRg|</option></select>
<p>Cells average all displayed runs with these two inputs. Select individual runs below to filter.</p><table id="heat"></table></section>
<table><thead><tr><th>Run</th><th>Scene</th><th>Inputs</th><th>Peak A2</th><th>Final local km/s</th><th>Mean |ΔRg| kpc</th></tr></thead><tbody id="rows"></tbody></table>
<script>const runs=)html" +
                       data + R"html(;
const el=id=>document.getElementById(id),metric=el('metric'),plot=el('plot'),ctx=plot.getContext('2d'),active=new Set();
el('headline').textContent=runs.length+' simulations';
['Outer two-arm amplitude','Local dispersion (km/s)','Mean |ΔRg| (kpc)','Height (kpc)','Streaming (km/s)','Relative energy drift'].forEach(s=>metric.add(new Option(s)));
const col=i=>'hsl('+((i*135+182)%360)+' 78% 68%)';
const axes=[...new Set(runs.flatMap(r=>Object.keys(r.args)))].filter(a=>a!=='seed');
const levels=a=>new Set(runs.map(r=>r.args[a]).filter(v=>v!=null)).size;
axes.sort((a,b)=>levels(b)-levels(a));
if(axes.length>=2){
 el('response').hidden=false;
 for(const id of ['horizontal','vertical']){for(const a of axes)el(id).add(new Option(a));el(id).onchange=draw}
 el('vertical').selectedIndex=1;el('effect').onchange=draw;
}
function heatmap(){
 if(axes.length<2)return;
 const x=el('horizontal').value,y=el('vertical').value,k=el('effect').selectedIndex;
 const rows=runs.filter((r,i)=>(!active.size||active.has(i))&&r.args[x]!=null&&r.args[y]!=null);
 const values=a=>[...new Set(rows.map(r=>r.args[a]))].sort((a,b)=>a-b);
 const table=el('heat');table.replaceChildren();let tr=table.insertRow();tr.insertCell().textContent=y+' / '+x;
 const xs=values(x);for(const a of xs)tr.insertCell().textContent=a;
 const effect=r=>[r.peak,r.points.at(-1)[2],r.points.at(-1)[3]][k];
 const max=Math.max(1e-8,...rows.map(effect).filter(Number.isFinite));
 for(const b of values(y)){tr=table.insertRow();tr.insertCell().textContent=b;
 for(const a of xs){const v=rows.filter(r=>r.args[x]===a&&r.args[y]===b).map(effect).filter(Number.isFinite);
 const c=tr.insertCell();if(v.length){const avg=v.reduce((a,b)=>a+b,0)/v.length;c.textContent=avg.toFixed(3);c.style.background='hsl('+(214-175*avg/max)+' 65% 30%)';c.title=v.length+' runs'}else c.textContent='—'}}
}
function draw(){
 heatmap();
 const k=metric.selectedIndex+1;
 let lo=0,hi=0,end=0;
 runs.forEach((r,i)=>{if(active.size&&!active.has(i))return;for(const p of r.points){if(p[k]==null)continue;lo=Math.min(lo,p[k]);hi=Math.max(hi,p[k]);end=Math.max(end,p[0])}});
 if(hi===lo)hi++;ctx.clearRect(0,0,1200,480);ctx.font='16px system-ui';ctx.fillStyle='#a4bfd5';ctx.lineWidth=1;
 for(let j=0;j<=5;j++){ctx.fillText((lo+(hi-lo)*j/5).toPrecision(3),8,435-82*j);ctx.fillText((end*j/5).toFixed(0),94+209*j,465);ctx.strokeStyle='#293e51';ctx.beginPath();ctx.moveTo(96,430-j*82);ctx.lineTo(1160,430-j*82);ctx.stroke()}
 runs.forEach((r,i)=>{if(active.size&&!active.has(i))return;ctx.strokeStyle=col(i);ctx.lineWidth=2.6;ctx.beginPath();let start=true;for(const p of r.points){if(p[k]==null){start=true;continue}ctx[start?'moveTo':'lineTo'](96+1050*p[0]/(end||1),430-410*(p[k]-lo)/(hi-lo));start=false}ctx.stroke()});
}
runs.forEach((r,i)=>{let tr=el('rows').insertRow(),p=r.points.at(-1);for(let v of [r.id,r.name,JSON.stringify(r.args),r.peak,p[2],p[3]])tr.insertCell().textContent=typeof v==='number'?v.toFixed(3):v??'—';tr.cells[0].style.color=col(i);tr.onclick=e=>{if(!e.shiftKey)active.clear();active.add(i);draw()}});
metric.onchange=draw;el('all').onclick=()=>{active.clear();draw()};draw();</script>)html";
    atomicText(root / (prefix + "report.html"), page);
    std::cout << runs.size() << " completed runs in " << root << '\n';
}
} // namespace spiralwake
