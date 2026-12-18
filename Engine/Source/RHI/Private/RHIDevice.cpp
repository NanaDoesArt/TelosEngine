#include "Core.h"
#include "Modules/ModuleManager.h"
#include "RHI/RHIBackend.h"
#include "RHI/RHIDevice.h"

#include <cstring>

// Backend discovery and device construction are implementation concerns. The module
// entry point only owns module lifetime; callers interact through this public factory.
TUniquePtr<IRHIDevice> CreateRHIDevice(const FRHIDeviceDesc& Desc)
{
    const TArray<IRHIBackend*> RegisteredBackends =
        FModuleManager::Get().GetModularFeatures<IRHIBackend>();

    TArray<IRHIBackend*> Candidates;
    for (IRHIBackend* Backend : RegisteredBackends)
    {
        if (Backend && Backend->SupportsAPI(Desc.GraphicsAPI))
        {
            Candidates.Add(Backend);
        }
    }

    while (!Candidates.IsEmpty())
    {
        int32_t BestIndex = 0;
        for (int32_t Index = 1; Index < Candidates.Num(); ++Index)
        {
            IRHIBackend* Candidate = Candidates[Index];
            IRHIBackend* CurrentBest = Candidates[BestIndex];
            if (Candidate->GetPriority() > CurrentBest->GetPriority()
                || (Candidate->GetPriority() == CurrentBest->GetPriority()
                    && std::strcmp(Candidate->GetName(), CurrentBest->GetName()) < 0))
            {
                BestIndex = Index;
            }
        }

        IRHIBackend* Backend = Candidates[BestIndex];
        Candidates.RemoveAt(BestIndex);

        TELOS_LOG(LogCore, Info,
            "[RHI] Trying backend '{}' for graphics API {} (priority {}).",
            Backend->GetName(),
            static_cast<uint32_t>(Desc.GraphicsAPI),
            Backend->GetPriority());

        TUniquePtr<IRHIDevice> Device = Backend->CreateDevice();
        if (!Device.IsValid())
        {
            TELOS_LOG(LogCore, Warning,
                "[RHI] Backend '{}' did not create a device; trying the next provider.",
                Backend->GetName());
            continue;
        }

        if (Device->Initialize(Desc))
        {
            return Device;
        }

        TELOS_LOG(LogCore, Warning,
            "[RHI] Backend '{}' failed device initialization; shutting it down and trying the next provider.",
            Backend->GetName());
        Device->Shutdown();
        Device.Reset();
    }

    TELOS_LOG(LogCore, Error,
        "[RHI] No registered backend could initialize a device for graphics API {}.",
        static_cast<uint32_t>(Desc.GraphicsAPI));
    return TUniquePtr<IRHIDevice>();
}
