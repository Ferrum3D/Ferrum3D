#pragma once
#include <FerrumCli/CommandLine.h>

namespace FE::FerrumCli
{
    struct FE_META(Cli::Parent::Of<FerrumCli::CommandLine>() + Cli::Name("editor") + Cli::Description("Open the editor"))
        EditorCommand final : public Launch
    {
        FE_RTTI("6A590772-FE3B-4080-A79C-857B64611309");
        FE_RTTI_Reflect();

        [[nodiscard]] Env::ApplicationInfo GetApplicationInfo(const ProjectDescriptor& project) const override;
        [[nodiscard]] int32_t Execute(const ProjectDescriptor& project) const override;
    };


    struct FE_META(Cli::Extends::Of<FerrumCli::EditorCommand>() + Cli::Description("Editor options")) EditorOptions final
        : public Cli::Extension
    {
        FE_RTTI("41B2A240-CACA-40CA-B48D-D56419D780F6");
        FE_RTTI_Reflect();

        FE_META(Cli::Description("Serve the Model Context Protocol for AI agents; `ferrum mcp` connects to the editor"))
        Cli::Flag m_mcp;
    };


    struct FE_META(Cli::Parent::Of<FerrumCli::CommandLine>() + Cli::Name("mcp")
                   + Cli::Description("Connect an MCP client on standard input and output to a running editor of this project"))
        McpCommand final : public Command
    {
        FE_RTTI("A379BC37-18F8-47A5-98BB-EC4951DF5D01");
        FE_RTTI_Reflect();

        FE_META(Cli::Description("Start `ferrum editor --mcp` when no editor of this project serves MCP"))
        Cli::Flag m_launch;
        FE_META(
            Cli::Description("Project file of the editor that --launch starts, project.json next to the executable by default")
            + Cli::ValueName("path"))
        Cli::Option m_project;

        [[nodiscard]] int32_t Execute(const ProjectDescriptor& project) const override;
    };


    struct FE_META(Cli::Parent::Of<FerrumCli::CommandLine>() + Cli::Description("Import source assets")) Import final
        : public Command
    {
        FE_RTTI("3F4138AA-84A9-4C02-889B-0E2B090BE723");
        FE_RTTI_Reflect();

        FE_META(Cli::Description("Source asset to import") + Cli::ValueName("path"))
        Cli::Option m_asset;
        FE_META(Cli::Description("Type UUID for a source-less serialized asset") + Cli::ValueName("UUID"))
        Cli::Option m_assetType;
        FE_META(Cli::Description("Generated .asset file") + Cli::ValueName("path"))
        Cli::Option m_output;

        [[nodiscard]] int32_t Execute(const ProjectDescriptor& project) const override;
    };


    struct FE_META(Cli::Parent::Of<FerrumCli::CommandLine>() + Cli::Description("Build an asset graph")) Build final
        : public Command
    {
        FE_RTTI("4D105B8D-0E84-460B-98BC-8A4C3710A193");
        FE_RTTI_Reflect();

        FE_META(Cli::Description(".asset file to build") + Cli::ValueName("path"))
        Cli::Option m_asset;
        FE_META(Cli::Description("Build every .asset file in the depots, in dependency order"))
        Cli::Flag m_all;
        FE_META(Cli::Description("Depot directories searched for .asset files, separated by ';'") + Cli::ValueName("directories"))
        Cli::Option m_depot;
        FE_META(Cli::Description("Asset source depot root (required for file-backed assets)") + Cli::ValueName("directory"))
        Cli::Option m_sourceRoot;
        FE_META(Cli::Description("Artifact output directory") + Cli::ValueName("directory"))
        Cli::Option m_output;

        [[nodiscard]] int32_t Execute(const ProjectDescriptor& project) const override;
    };


    struct FE_META(Cli::Parent::Of<FerrumCli::CommandLine>()
                   + Cli::Description("Keep the artifacts of depots up to date while running")) Serve final : public Command
    {
        FE_RTTI("F282375C-2C98-4CFF-B467-D05FD38283DD");
        FE_RTTI_Reflect();

        FE_META(Cli::Description("Depot directories searched for .asset files, separated by ';'") + Cli::ValueName("directories"))
        Cli::Option m_depot;
        FE_META(Cli::Description("Asset source depot root, for a single depot") + Cli::ValueName("directory"))
        Cli::Option m_sourceRoot;
        FE_META(Cli::Description("Artifact output directory") + Cli::ValueName("directory"))
        Cli::Option m_output;
        FE_META(Cli::Description("Check every asset at startup instead of only the files changed since the previous run"))
        Cli::Flag m_fullScan;
        FE_META(Cli::Description("Watch directories instead of reading the volume change journal"))
        Cli::Flag m_noJournal;

        [[nodiscard]] int32_t Execute(const ProjectDescriptor& project) const override;
    };


    struct FE_META(Cli::Parent::Of<FerrumCli::CommandLine>() + Cli::Description("Print the status of a running asset server"))
        Status final : public Command
    {
        FE_RTTI("CDEDACC0-8921-43BC-AB33-78F82828CCE5");
        FE_RTTI_Reflect();

        FE_META(Cli::Description("Artifact output directory of the server") + Cli::ValueName("directory"))
        Cli::Option m_output;

        [[nodiscard]] int32_t Execute(const ProjectDescriptor& project) const override;
    };


    struct FE_META(Cli::Parent::Of<FerrumCli::CommandLine>()
                   + Cli::Description("Compile the shader permutation manifest of a catalog into its precompiled shaders"))
        BuildShaderCache final : public Command
    {
        FE_RTTI("B3EAB519-1B54-458B-8D47-74169A925F52");
        FE_RTTI_Reflect();

        FE_META(Cli::Description("Depot directories with the shader packages, separated by ';'") + Cli::ValueName("directories"))
        Cli::Option m_depot;
        FE_META(Cli::Description("Asset source depot root, for a single depot") + Cli::ValueName("directory"))
        Cli::Option m_sourceRoot;
        FE_META(Cli::Description("Artifact output directory with the manifest") + Cli::ValueName("directory"))
        Cli::Option m_output;
        FE_META(Cli::Description("Compile unoptimized shaders with debug information instead of optimized ones"))
        Cli::Flag m_debug;

        [[nodiscard]] int32_t Execute(const ProjectDescriptor& project) const override;
    };


    struct FE_META(Cli::Parent::Of<FerrumCli::CommandLine>() + Cli::Name("script")
                   + Cli::Description("Run development scripts and write their declarations")) ScriptCommand final
        : public Command
    {
        FE_RTTI("EDDC208C-17F5-480A-9878-51929CB9CAC0");
        FE_RTTI_Reflect();
    };


    struct FE_META(Cli::Parent::Of<FerrumCli::ScriptCommand>() + Cli::Name("run")
                   + Cli::Description("Run a script in the editor once the world is ready, then exit with its result"))
        ScriptRunCommand final : public Launch
    {
        FE_RTTI("73A23DCB-1432-4C20-9189-C6A083D78E34");
        FE_RTTI_Reflect();

        FE_META(Cli::Description("Script file: a path, or a module of the project such as @project/Scripts/scatter")
                + Cli::ValueName("path"))
        Cli::Option m_file;
        FE_META(Cli::Description("Keep the editor open after the script finished"))
        Cli::Flag m_keepOpen;

        [[nodiscard]] Env::ApplicationInfo GetApplicationInfo(const ProjectDescriptor& project) const override;
        [[nodiscard]] int32_t Execute(const ProjectDescriptor& project) const override;
    };


    struct FE_META(Cli::Parent::Of<FerrumCli::ScriptCommand>() + Cli::Name("api")
                   + Cli::Description("Write ferrum.d.luau, the Luau declarations of the development API, for luau-lsp"))
        ScriptApiCommand final : public Command
    {
        FE_RTTI("52D34BF2-4068-4235-A3B6-F381B88825C9");
        FE_RTTI_Reflect();

        FE_META(Cli::Description("Directory that receives ferrum.d.luau") + Cli::ValueName("directory"))
        Cli::Option m_output;

        [[nodiscard]] int32_t Execute(const ProjectDescriptor& project) const override;
    };


    //! @brief Register the development commands, the asset pipeline and the console of development game clients.
    //!
    //! Call it from the entry point of development builds.
    void LinkTools();
} // namespace FE::FerrumCli
