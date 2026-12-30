// Fill out your copyright notice in the Description page of Project Settings.

using UnrealBuildTool;

public class vrPrototype : ModuleRules
{
    public vrPrototype(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(new string[] {
            "Core",
            "CoreUObject",
            "Engine",
            "InputCore",
            "UMG",           // Добавлено для поддержки UUserWidget
            "BleUtilities",
            "AndroidPermission",
            "OnlineSubsystem"
		});

        // Включаем модули Slate для кастомной отрисовки графиков и работы с примитивами
        PrivateDependencyModuleNames.AddRange(new string[] {
            "Slate",
            "SlateCore",
            "PICOXRHMD",
            "PXRPlugin",
            "HTTP",
            "Json",
            "Sockets",
            "Networking"
        });

        // Uncomment if you are using online features
        // PrivateDependencyModuleNames.Add("OnlineSubsystem");

        // To include OnlineSubsystemSteam, add it to the plugins section in your uproject file with the Enabled attribute set to true
    }
}
