#include "Core.h"
#include "Modules/ModuleManager.h"
#include "ReflectionRegistry.h"
#include "TypeRegistration.h"
#include "MemoryArchive.h"
#include "Serialization.h"

TELOS_MODULE_ALLOCATORS

#include <cstdint>
#include <cstring>
#include <utility>
#include <iostream>

namespace
{
    constexpr const char* TestModuleName = TELOS_CURRENT_MODULE_NAME;

    enum class ETestWideEnum : long
    {
        First = 1,
        Second = 2
    };

    struct FTestNestedValue
    {
        int32_t Id = 0;
        float Weight = 0.0f;
    };

    struct FTestCustomValue
    {
        uint64_t Payload = 0;

        bool Serialize(FArchive& Archive)
        {
            Archive << Payload;
            return !Archive.IsError();
        }
    };

    struct FTestPayload
    {
        int32_t Counter = 0;
        FString Label;
        FTestNestedValue Nested;
        TArray<FTestNestedValue> Items;
        TMap<int32_t, FTestCustomValue> Values;
        FTestCustomValue Custom;
        ETestWideEnum Mode = ETestWideEnum::First;
    };

    bool Check(bool bCondition, const char* Message)
    {
        if (bCondition)
            return true;
        std::cerr << "[SerializationTests] FAILED: " << Message << "\n";
        return false;
    }

    bool RegisterTypes(FReflectionRegistry& Registry, const FString& ModuleName)
    {
        if (Registry.RegisterModulePackage(
                ModuleName, FString("/Tests/SerializationTests")) == false)
            return false;

        if (Registry.RegisterType<ETestWideEnum>(
                ModuleName, ETypeKind::Enum) == ETypeRegistrationResult::Failed)
            return false;

        if (RegisterReflectedType<FTestNestedValue>(
                ModuleName, ETypeKind::Struct, "FTestNestedValue",
                RREFLECT_PROPERTY(FTestNestedValue, Id, "Id"),
                RREFLECT_PROPERTY(FTestNestedValue, Weight, "Weight"))
                == ETypeRegistrationResult::Failed)
            return false;

        FMetadata CustomMetadata;
        if (!CustomMetadata.Add("Version", "1"))
            return false;
        if (RegisterReflectedTypeWithMetadata<FTestCustomValue>(
                ModuleName, ETypeKind::Struct, "FTestCustomValue",
                std::move(CustomMetadata))
                == ETypeRegistrationResult::Failed)
            return false;

        if (RegisterReflectedType<FTestPayload>(
                ModuleName, ETypeKind::Struct, "FTestPayload",
                RREFLECT_PROPERTY(FTestPayload, Counter, "Counter"),
                RREFLECT_PROPERTY(FTestPayload, Label, "Label"),
                RREFLECT_PROPERTY(FTestPayload, Nested, "Nested"),
                RREFLECT_PROPERTY(FTestPayload, Items, "Items"),
                RREFLECT_PROPERTY(FTestPayload, Values, "Values"),
                RREFLECT_PROPERTY(FTestPayload, Custom, "Custom"),
                RREFLECT_PROPERTY(FTestPayload, Mode, "Mode"))
                == ETypeRegistrationResult::Failed)
            return false;

        return true;
    }

    bool TestReflectedRoundTrip(const FTypeInfoHandle& Type)
    {
        FTestPayload Source;
        Source.Counter = -2718;
        Source.Label = FString("field-stream-round-trip");
        Source.Nested.Id = 17;
        Source.Nested.Weight = 1.25f;
        Source.Custom.Payload = 0x0123456789ABCDEFull;
        Source.Mode = ETestWideEnum::Second;

        FTestNestedValue& First = Source.Items.Emplace();
        First.Id = 101;
        First.Weight = 2.5f;
        FTestNestedValue& Second = Source.Items.Emplace();
        Second.Id = 202;
        Second.Weight = 5.0f;

        FTestCustomValue MapValue;
        MapValue.Payload = 0xFEDCBA9876543210ull;
        Source.Values.Add(42, MapValue);

        TArray<uint8_t> Bytes;
        FMemoryWriter Writer(Bytes);
        if (!SerializeReflected(Writer, &Source, Type) || Writer.IsError())
            return Check(false, "reflected writer failed");

        FTestPayload Loaded;
        FMemoryReader Reader(Bytes);
        if (!SerializeReflected(Reader, &Loaded, Type) ||
            Reader.IsError() || !Reader.IsAtEnd())
            return Check(false, "reflected reader failed");

        if (!Check(Loaded.Counter == Source.Counter, "primitive field did not round-trip") ||
            !Check(std::strcmp(Loaded.Label.CStr(), Source.Label.CStr()) == 0, "string field did not round-trip") ||
            !Check(Loaded.Nested.Id == Source.Nested.Id &&
                   Loaded.Nested.Weight == Source.Nested.Weight, "nested struct did not round-trip") ||
            !Check(Loaded.Items.Num() == 2 &&
                   Loaded.Items[0].Id == 101 &&
                   Loaded.Items[1].Id == 202, "array of reflected structs did not round-trip") ||
            !Check(Loaded.Values.Num() == 1 &&
                   Loaded.Values.Find(42) &&
                   Loaded.Values.Find(42)->Payload == MapValue.Payload,
                   "map with custom-serialized values did not round-trip") ||
            !Check(Loaded.Custom.Payload == Source.Custom.Payload,
                   "automatic custom value serializer was not invoked") ||
            !Check(static_cast<long>(Loaded.Mode) == static_cast<long>(Source.Mode),
                   "enum with platform-sized underlying type did not round-trip"))
            return false;

        TArray<uint8_t> CorruptedBytes = Bytes;
        CorruptedBytes[0] ^= 0x01u;
        FTestPayload CorruptedValue;
        FMemoryReader CorruptReader(CorruptedBytes);
        if (!Check(!SerializeReflected(CorruptReader, &CorruptedValue, Type) &&
                   CorruptReader.IsError(), "corrupt reflected-stream tag was accepted"))
            return false;

        return true;
    }

    bool TestUnknownAndMissingFieldCompatibility(const FTypeInfoHandle& Type)
    {
        // Construct the version-1 property stream from an older producer: Counter is
        // present, Label and the other current fields are absent, and RemovedField no
        // longer exists in the current reflected type.
        TArray<uint8_t> CounterPayload;
        FMemoryWriter CounterWriter(CounterPayload);
        int32_t StoredCounter = 8675309;
        CounterWriter << StoredCounter;
        if (CounterWriter.IsError())
            return Check(false, "could not construct legacy counter payload");

        TArray<uint8_t> RemovedPayload;
        RemovedPayload.Add(static_cast<uint8_t>(0xA5u));

        TArray<uint8_t> Bytes;
        FMemoryWriter Writer(Bytes);
        uint32_t Tag = 0x50524654u; // TFRP
        uint32_t StreamVersion = 1u;
        FString TypePath = Type->Path.IsEmpty() ? Type->Name : Type->Path;
        uint32_t SchemaVersion = 1u;
        uint32_t FieldCount = 2u;
        Writer << Tag;
        Writer << StreamVersion;
        Writer << TypePath;
        Writer << SchemaVersion;
        Writer << FieldCount;

        FString CounterName("Counter");
        FString CounterSignature("P:i32");
        uint64_t CounterSize = static_cast<uint64_t>(CounterPayload.Num());
        Writer << CounterName;
        Writer << CounterSignature;
        Writer << CounterSize;
        Writer.SerializeBytes(CounterPayload.GetData(), CounterSize);

        FString RemovedName("RemovedField");
        FString RemovedSignature("P:u8");
        uint64_t RemovedSize = static_cast<uint64_t>(RemovedPayload.Num());
        Writer << RemovedName;
        Writer << RemovedSignature;
        Writer << RemovedSize;
        Writer.SerializeBytes(RemovedPayload.GetData(), RemovedSize);
        if (Writer.IsError())
            return Check(false, "could not construct compatibility field stream");

        FTestPayload Loaded;
        Loaded.Label = FString("keep-constructor-default");
        Loaded.Custom.Payload = 0xAABBCCDDEEFF0011ull;
        FMemoryReader Reader(Bytes);
        if (!SerializeReflected(Reader, &Loaded, Type) ||
            Reader.IsError() || !Reader.IsAtEnd())
            return Check(false, "unknown field or absent current field broke compatibility");

        return Check(Loaded.Counter == StoredCounter,
                     "known field was not loaded from the older stream") &&
               Check(std::strcmp(Loaded.Label.CStr(), "keep-constructor-default") == 0,
                     "missing field did not preserve its constructor/default value") &&
               Check(Loaded.Custom.Payload == 0xAABBCCDDEEFF0011ull,
                     "missing custom field was overwritten");
    }

    bool TestCanonicalIntegerWidths()
    {
        TArray<uint8_t> Bytes;
        FMemoryWriter Writer(Bytes);
        long LongValue = 123456;
        wchar_t WideCharacter = static_cast<wchar_t>(L'Z');
        Writer << LongValue;
        Writer << WideCharacter;
        if (!Check(!Writer.IsError() && Bytes.Num() == 12,
                   "long and wchar_t did not use canonical 64-bit and 32-bit widths"))
            return false;

        long LoadedLong = 0;
        wchar_t LoadedWideCharacter = 0;
        FMemoryReader Reader(Bytes);
        Reader << LoadedLong;
        Reader << LoadedWideCharacter;
        return Check(!Reader.IsError() && Reader.IsAtEnd() &&
                     LoadedLong == LongValue &&
                     LoadedWideCharacter == WideCharacter,
                     "canonical integer widths did not round-trip");
    }
}

int main()
{
    const FString ModuleName(TestModuleName);
    FModuleManager& Modules = FModuleManager::Get();
    if (!Check(Modules.RegisterPermanentModuleLeaseDomain(ModuleName),
               "could not register the test module lease domain"))
        return 1;

    FReflectionRegistry& Registry = FReflectionRegistry::Get();
    if (!Check(RegisterTypes(Registry, ModuleName),
               "could not register serialization fixture types"))
        return 1;

    const FTypeInfoHandle PayloadType = Registry.FindTypeHandle<FTestPayload>();
    if (!Check(static_cast<bool>(PayloadType), "payload type handle is unavailable"))
        return 1;

    if (!TestCanonicalIntegerWidths() ||
        !TestReflectedRoundTrip(PayloadType) ||
        !TestUnknownAndMissingFieldCompatibility(PayloadType))
        return 1;

    std::cout << "[SerializationTests] All serialization regressions passed.\n";
    return 0;
}
