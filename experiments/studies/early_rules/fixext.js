const fs=require('fs');
let s=fs.readFileSync('ext_experiment.cpp','utf8');
const rep=(a,b)=>{ if(!s.includes(a)) throw new Error('missing '+a.slice(0,50)); s=s.replace(a,()=>b); };
rep("    auto t0 = std::chrono::steady_clock::now();\n    extend(ext, mlo, mhi, &st);","    auto t0 = std::chrono::steady_clock::now();\n    if (mode != \"nodes\") extend(ext, mlo, mhi, &st);   // nodes: custom orders are registered first (their registration re-verifies the frozen CRCs)");
rep("        std::atomic<size_t> next{0}; std::vector<std::thread> pool;\n        for (int t = 0; t < threads; ++t) pool.emplace_back([&] { for (size_t i; (i = next++) < items.size();) {\n            auto& it = items[i]; V32StubWorkunit w{};","        extend(ext, mlo, mhi, &st);\n        std::atomic<size_t> next{0}; std::vector<std::thread> pool;\n        for (int t = 0; t < threads; ++t) pool.emplace_back([&] { for (size_t i; (i = next++) < items.size();) {\n            auto& it = items[i]; V32StubWorkunit w{};");
fs.writeFileSync('ext_experiment.cpp',s);
