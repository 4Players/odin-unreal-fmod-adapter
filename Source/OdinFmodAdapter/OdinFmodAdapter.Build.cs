// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class OdinFmodAdapter : ModuleRules
{
	public OdinFmodAdapter(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"FMODStudio",
				"Odin"
			}
			);
			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"Slate",
				"SlateCore",
				"OdinLibrary"
			}
			);
	}
}
