using UnrealBuildTool;
using System.Collections.Generic;

public class WildlandDrivesTarget : TargetRules
{
    public WildlandDrivesTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.V5;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_6;
        ExtraModuleNames.Add("WildlandDrives");
    }
}