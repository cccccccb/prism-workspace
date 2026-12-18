#include "prism/lumen/compiler.hpp"

#include "lowerer_p.hpp"
#include "module_loader_p.hpp"

namespace prism::lumen {

CompileResult CompileFile(const std::filesystem::path &entry_path, const CompileOptions &options)
{
    ModuleLoader loader(options);
    const ModuleDag dag = loader.LoadFromFile(entry_path);

    IrLowerer lowerer(dag, options);
    CompileResult result;
    result.ir = lowerer.Lower();
    result.summary = ir::SummarizePackageIR(result.ir);
    return result;
}

CompileResult CompileMemory(std::string_view source, std::string_view uri,
                            const CompileOptions &options)
{
    ModuleLoader loader(options);
    const ModuleDag dag = loader.LoadFromMemory(source, uri);

    IrLowerer lowerer(dag, options);
    CompileResult result;
    result.ir = lowerer.Lower();
    result.summary = ir::SummarizePackageIR(result.ir);
    return result;
}

} // namespace prism::lumen
