#include "Core.h"
#include "Modules/ModuleManager.h"
#include "ReflectionRegistry.h"
#include "TypeRegistration.h"
#include "MemoryArchive.h"
#include "Serialization.h"

TELOS_MODULE_ALLOCATORS

#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <type_traits>

namespace
{
    bool SerializeTestMatrix4x4f(FArchive& Archive, void* Value)
    {
        if (!Value)
        {
            Archive.SetError();
            return false;
        }
        FMatrix4x4f& Matrix = *static_cast<FMatrix4x4f*>(Value);
        for (float& Element : Matrix.Values)
            Archive << Element;
        return !Archive.IsError();
    }
}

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
        FVector2f Vector2;
        FVector2d Vector2d;
        FVector3f Vector;
        FVector3d Vector3d;
        FTransform3f Transform;
        FLinearColor Color;
        FColor PackedColor;
        FIntRect Rect;
        FMatrix4x4f Matrix;
        TArray<FTestNestedValue> Items;
        TMap<int32_t, FTestCustomValue> Values;
        TArray<TArray<int32_t>> NestedArrays;
        TMap<int32_t, TArray<FTestNestedValue>> NestedMapArrays;
        FTestCustomValue Custom;
        ETestWideEnum Mode = ETestWideEnum::First;
    };

    struct FTestArchivePurposePayload
    {
        int32_t CommonValue = 0;
        int32_t TransientValue = 0;
        int32_t DuplicateTransientValue = 0;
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

        if (RegisterReflectedType<FVector2f>(
                ModuleName, ETypeKind::Struct, "FVector2f",
                RREFLECT_PROPERTY(FVector2f, X, "X"),
                RREFLECT_PROPERTY(FVector2f, Y, "Y"))
                == ETypeRegistrationResult::Failed)
            return false;

        if (RegisterReflectedType<FVector2d>(
                ModuleName, ETypeKind::Struct, "FVector2d",
                RREFLECT_PROPERTY(FVector2d, X, "X"),
                RREFLECT_PROPERTY(FVector2d, Y, "Y"))
                == ETypeRegistrationResult::Failed)
            return false;

        if (RegisterReflectedType<FVector3d>(
                ModuleName, ETypeKind::Struct, "FVector3d",
                RREFLECT_PROPERTY(FVector3d, X, "X"),
                RREFLECT_PROPERTY(FVector3d, Y, "Y"),
                RREFLECT_PROPERTY(FVector3d, Z, "Z"))
                == ETypeRegistrationResult::Failed)
            return false;

        if (RegisterReflectedType<FRotator3f>(
                ModuleName, ETypeKind::Struct, "FRotator3f",
                RREFLECT_PROPERTY(FRotator3f, Pitch, "Pitch"),
                RREFLECT_PROPERTY(FRotator3f, Yaw, "Yaw"),
                RREFLECT_PROPERTY(FRotator3f, Roll, "Roll"))
                == ETypeRegistrationResult::Failed)
            return false;

        if (RegisterReflectedType<FVector3f>(
                ModuleName, ETypeKind::Struct, "FVector3f",
                RREFLECT_PROPERTY(FVector3f, X, "X"),
                RREFLECT_PROPERTY(FVector3f, Y, "Y"),
                RREFLECT_PROPERTY(FVector3f, Z, "Z"))
                == ETypeRegistrationResult::Failed)
            return false;

        if (RegisterReflectedType<FTransform3f>(
                ModuleName, ETypeKind::Struct, "FTransform3f",
                RREFLECT_PROPERTY(FTransform3f, Translation, "Translation"),
                RREFLECT_PROPERTY(FTransform3f, Rotation, "Rotation"),
                RREFLECT_PROPERTY(FTransform3f, Scale, "Scale"))
                == ETypeRegistrationResult::Failed)
            return false;

        if (RegisterReflectedType<FLinearColor>(
                ModuleName, ETypeKind::Struct, "FLinearColor",
                RREFLECT_PROPERTY(FLinearColor, R, "R"),
                RREFLECT_PROPERTY(FLinearColor, G, "G"),
                RREFLECT_PROPERTY(FLinearColor, B, "B"),
                RREFLECT_PROPERTY(FLinearColor, A, "A"))
                == ETypeRegistrationResult::Failed)
            return false;

        if (RegisterReflectedType<FColor>(
                ModuleName, ETypeKind::Struct, "FColor",
                RREFLECT_PROPERTY(FColor, R, "R"),
                RREFLECT_PROPERTY(FColor, G, "G"),
                RREFLECT_PROPERTY(FColor, B, "B"),
                RREFLECT_PROPERTY(FColor, A, "A"))
                == ETypeRegistrationResult::Failed)
            return false;

        if (RegisterReflectedType<FIntPoint>(
                ModuleName, ETypeKind::Struct, "FIntPoint",
                RREFLECT_PROPERTY(FIntPoint, X, "X"),
                RREFLECT_PROPERTY(FIntPoint, Y, "Y"))
                == ETypeRegistrationResult::Failed)
            return false;

        if (RegisterReflectedType<FIntRect>(
                ModuleName, ETypeKind::Struct, "FIntRect",
                RREFLECT_PROPERTY(FIntRect, Min, "Min"),
                RREFLECT_PROPERTY(FIntRect, Max, "Max"))
                == ETypeRegistrationResult::Failed)
            return false;

        if (RegisterReflectedTypeWithSerializer<FMatrix4x4f>(
                ModuleName, ETypeKind::Struct, "FMatrix4x4f",
                &SerializeTestMatrix4x4f)
                == ETypeRegistrationResult::Failed)
            return false;

        if (RegisterReflectedType<FTestNestedValue>(
                ModuleName, ETypeKind::Struct, "FTestNestedValue",
                RREFLECT_PROPERTY(FTestNestedValue, Id, "Id"),
                RREFLECT_PROPERTY(FTestNestedValue, Weight, "Weight"))
                == ETypeRegistrationResult::Failed)
            return false;

        if (RegisterReflectedType<FTestCustomValue>(
                ModuleName, ETypeKind::Struct, "FTestCustomValue")
                == ETypeRegistrationResult::Failed)
            return false;

        if (RegisterReflectedType<FTestPayload>(
                ModuleName, ETypeKind::Struct, "FTestPayload",
                RREFLECT_PROPERTY(FTestPayload, Counter, "Counter"),
                RREFLECT_PROPERTY(FTestPayload, Label, "Label"),
                RREFLECT_PROPERTY(FTestPayload, Nested, "Nested"),
                RREFLECT_PROPERTY(FTestPayload, Vector2, "Vector2"),
                RREFLECT_PROPERTY(FTestPayload, Vector2d, "Vector2d"),
                RREFLECT_PROPERTY(FTestPayload, Vector, "Vector"),
                RREFLECT_PROPERTY(FTestPayload, Vector3d, "Vector3d"),
                RREFLECT_PROPERTY(FTestPayload, Transform, "Transform"),
                RREFLECT_PROPERTY(FTestPayload, Color, "Color"),
                RREFLECT_PROPERTY(FTestPayload, PackedColor, "PackedColor"),
                RREFLECT_PROPERTY(FTestPayload, Rect, "Rect"),
                RREFLECT_PROPERTY(FTestPayload, Matrix, "Matrix"),
                RREFLECT_PROPERTY(FTestPayload, Items, "Items"),
                RREFLECT_PROPERTY(FTestPayload, Values, "Values"),
                RREFLECT_PROPERTY(FTestPayload, NestedArrays, "NestedArrays"),
                RREFLECT_PROPERTY(FTestPayload, NestedMapArrays, "NestedMapArrays"),
                RREFLECT_PROPERTY(FTestPayload, Custom, "Custom"),
                RREFLECT_PROPERTY(FTestPayload, Mode, "Mode"))
                == ETypeRegistrationResult::Failed)
            return false;

        FPropertyInfo CommonValue =
            RREFLECT_PROPERTY(FTestArchivePurposePayload, CommonValue, "CommonValue");
        FPropertyInfo TransientValue =
            RREFLECT_PROPERTY(FTestArchivePurposePayload, TransientValue, "TransientValue");
        FPropertyInfo DuplicateTransientValue =
            RREFLECT_PROPERTY(FTestArchivePurposePayload, DuplicateTransientValue, "DuplicateTransientValue");
        if (!TransientValue.Metadata.Add("Transient") ||
            !DuplicateTransientValue.Metadata.Add("DuplicateTransient"))
            return false;
        if (RegisterReflectedType<FTestArchivePurposePayload>(
                ModuleName, ETypeKind::Struct, "FTestArchivePurposePayload",
                std::move(CommonValue),
                std::move(TransientValue),
                std::move(DuplicateTransientValue))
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
        Source.Vector2 = FVector2f{0.5f, -1.5f};
        Source.Vector2d = FVector2d{2.25, -3.5};
        Source.Vector = FVector3f{1.25f, -2.5f, 3.75f};
        Source.Vector3d = FVector3d{4.5, 5.5, -6.5};
        Source.Transform.Translation = FVector3f{4.0f, 5.0f, 6.0f};
        Source.Transform.Rotation = FRotator3f{12.0f, 34.0f, 56.0f};
        Source.Transform.Scale = FVector3f{2.0f, 3.0f, 4.0f};
        Source.Color.R = 0.125f;
        Source.Color.G = 0.25f;
        Source.Color.B = 0.5f;
        Source.Color.A = 1.0f;
        Source.PackedColor = FColor{17, 34, 51, 68};
        Source.Rect.Min.X = 2;
        Source.Rect.Min.Y = 3;
        Source.Rect.Max.X = 101;
        Source.Rect.Max.Y = 202;
        Source.Matrix.Values[0] = 7.0f;
        Source.Matrix.Values[5] = 8.0f;
        Source.Matrix.Values[10] = 9.0f;
        Source.Matrix.Values[15] = 1.0f;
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

        TArray<int32_t>& InnerArray = Source.NestedArrays.Emplace();
        InnerArray.Add(4);
        InnerArray.Add(8);
        TArray<int32_t>& SecondInnerArray = Source.NestedArrays.Emplace();
        SecondInnerArray.Add(15);

        TArray<FTestNestedValue> NestedMappedValues;
        FTestNestedValue& NestedMappedFirst = NestedMappedValues.Emplace();
        NestedMappedFirst.Id = 303;
        NestedMappedFirst.Weight = 3.0f;
        FTestNestedValue& NestedMappedSecond = NestedMappedValues.Emplace();
        NestedMappedSecond.Id = 404;
        NestedMappedSecond.Weight = 4.0f;
        Source.NestedMapArrays.Add(7, NestedMappedValues);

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
            !Check(Loaded.Vector2.X == Source.Vector2.X &&
                   Loaded.Vector2.Y == Source.Vector2.Y &&
                   Loaded.Vector2d.X == Source.Vector2d.X &&
                   Loaded.Vector2d.Y == Source.Vector2d.Y &&
                   Loaded.Vector.X == Source.Vector.X &&
                   Loaded.Vector.Y == Source.Vector.Y &&
                   Loaded.Vector.Z == Source.Vector.Z &&
                   Loaded.Vector3d.X == Source.Vector3d.X &&
                   Loaded.Vector3d.Y == Source.Vector3d.Y &&
                   Loaded.Vector3d.Z == Source.Vector3d.Z,
                   "2D/3D float and double vector values did not round-trip") ||
            !Check(Loaded.Transform.Translation.X == Source.Transform.Translation.X &&
                   Loaded.Transform.Rotation.Yaw == Source.Transform.Rotation.Yaw &&
                   Loaded.Transform.Scale.Z == Source.Transform.Scale.Z,
                   "FTransform3f did not round-trip") ||
            !Check(Loaded.Color.R == Source.Color.R &&
                   Loaded.Color.G == Source.Color.G &&
                   Loaded.Color.B == Source.Color.B &&
                   Loaded.Color.A == Source.Color.A,
                   "FLinearColor did not round-trip") ||
            !Check(Loaded.PackedColor.R == 17 &&
                   Loaded.PackedColor.G == 34 &&
                   Loaded.PackedColor.B == 51 &&
                   Loaded.PackedColor.A == 68,
                   "FColor did not round-trip") ||
            !Check(Loaded.Rect.Min.X == 2 && Loaded.Rect.Min.Y == 3 &&
                   Loaded.Rect.Max.X == 101 && Loaded.Rect.Max.Y == 202,
                   "FIntRect did not round-trip") ||
            !Check(Loaded.Matrix.Values[0] == 7.0f &&
                   Loaded.Matrix.Values[5] == 8.0f &&
                   Loaded.Matrix.Values[10] == 9.0f &&
                   Loaded.Matrix.Values[15] == 1.0f,
                   "custom FMatrix4x4f serializer did not round-trip") ||
            !Check(Loaded.Items.Num() == 2 &&
                   Loaded.Items[0].Id == 101 &&
                   Loaded.Items[1].Id == 202, "array of reflected structs did not round-trip") ||
            !Check(Loaded.Values.Num() == 1 &&
                   Loaded.Values.Find(42) &&
                   Loaded.Values.Find(42)->Payload == MapValue.Payload,
                   "map with custom-serialized values did not round-trip") ||
            !Check(Loaded.NestedArrays.Num() == 2 &&
                   Loaded.NestedArrays[0].Num() == 2 &&
                   Loaded.NestedArrays[0][0] == 4 &&
                   Loaded.NestedArrays[0][1] == 8 &&
                   Loaded.NestedArrays[1].Num() == 1 &&
                   Loaded.NestedArrays[1][0] == 15,
                   "nested arrays did not round-trip") ||
            !Check(Loaded.NestedMapArrays.Num() == 1 &&
                   Loaded.NestedMapArrays.Find(7) &&
                   Loaded.NestedMapArrays.Find(7)->Num() == 2 &&
                   (*Loaded.NestedMapArrays.Find(7))[1].Id == 404,
                   "map values containing arrays did not round-trip") ||
            !Check(Loaded.Custom.Payload == Source.Custom.Payload,
                   "automatic custom value serializer was not invoked") ||
            !Check(static_cast<long>(Loaded.Mode) == static_cast<long>(Source.Mode),
                   "enum with platform-sized underlying type did not round-trip"))
            return false;

        TArray<uint8_t> TruncatedBytes = Bytes;
        TruncatedBytes.SetNum(Bytes.Num() - 1);
        FTestPayload TruncatedValue;
        FMemoryReader TruncatedReader(TruncatedBytes);
        if (!Check(!SerializeReflected(TruncatedReader, &TruncatedValue, Type) &&
                   TruncatedReader.IsError(), "truncated reflected payload was accepted"))
            return false;

        return true;
    }


    bool TestArchivePurposeFiltering(const FTypeInfoHandle& Type)
    {
        FTestArchivePurposePayload Source;
        Source.CommonValue = 11;
        Source.TransientValue = 22;
        Source.DuplicateTransientValue = 33;

        // Persistent data omits Transient, but keeps DuplicateTransient.
        TArray<uint8_t> PersistentBytes;
        FMemoryWriter PersistentWriter(PersistentBytes);
        {
            FScopedArchivePurpose Purpose(PersistentWriter, EArchivePurpose::Persistent);
            if (!SerializeReflected(PersistentWriter, &Source, Type) ||
                PersistentWriter.IsError())
                return Check(false, "persistent archive write failed");
        }

        FTestArchivePurposePayload PersistentLoaded;
        PersistentLoaded.CommonValue = -1;
        PersistentLoaded.TransientValue = -2;
        PersistentLoaded.DuplicateTransientValue = -3;
        FMemoryReader PersistentReader(PersistentBytes);
        {
            FScopedArchivePurpose Purpose(PersistentReader, EArchivePurpose::Persistent);
            if (!SerializeReflected(PersistentReader, &PersistentLoaded, Type) ||
                PersistentReader.IsError() || !PersistentReader.IsAtEnd())
                return Check(false, "persistent archive read failed");
        }
        if (!Check(PersistentLoaded.CommonValue == Source.CommonValue,
                   "persistent archive omitted an ordinary property") ||
            !Check(PersistentLoaded.TransientValue == -2,
                   "persistent archive serialized a Transient property") ||
            !Check(PersistentLoaded.DuplicateTransientValue == Source.DuplicateTransientValue,
                   "persistent archive incorrectly omitted DuplicateTransient"))
            return false;

        // Duplication retains Transient but omits DuplicateTransient.
        TArray<uint8_t> DuplicateBytes;
        FMemoryWriter DuplicateWriter(DuplicateBytes);
        {
            FScopedArchivePurpose Purpose(DuplicateWriter, EArchivePurpose::Duplicate);
            if (!SerializeReflected(DuplicateWriter, &Source, Type) ||
                DuplicateWriter.IsError())
                return Check(false, "duplicate archive write failed");
        }

        FTestArchivePurposePayload DuplicateLoaded;
        DuplicateLoaded.CommonValue = -1;
        DuplicateLoaded.TransientValue = -2;
        DuplicateLoaded.DuplicateTransientValue = -3;
        FMemoryReader DuplicateReader(DuplicateBytes);
        {
            FScopedArchivePurpose Purpose(DuplicateReader, EArchivePurpose::Duplicate);
            if (!SerializeReflected(DuplicateReader, &DuplicateLoaded, Type) ||
                DuplicateReader.IsError() || !DuplicateReader.IsAtEnd())
                return Check(false, "duplicate archive read failed");
        }

        return Check(DuplicateLoaded.CommonValue == Source.CommonValue,
                     "duplicate archive omitted an ordinary property") &&
               Check(DuplicateLoaded.TransientValue == Source.TransientValue,
                     "duplicate archive incorrectly omitted Transient") &&
               Check(DuplicateLoaded.DuplicateTransientValue == -3,
                     "duplicate archive serialized DuplicateTransient");
    }

    bool TestArchiveResourceLimits(const FTypeInfoHandle& Type)
    {
        FTestPayload Source;
        Source.Label = FString("resource-limit");
        Source.Items.Emplace();
        Source.Items.Emplace();

        TArray<uint8_t> ContainerBytes;
        FMemoryWriter ContainerWriter(ContainerBytes);
        ContainerWriter.SetMaxContainerElements(1);
        if (!Check(!SerializeReflected(ContainerWriter, &Source, Type) &&
                   ContainerWriter.IsError(),
                   "writer accepted a container larger than its element limit"))
            return false;

        TArray<uint8_t> StringBytes;
        FMemoryWriter StringWriter(StringBytes);
        StringWriter.SetMaxStringBytes(4);
        if (!Check(!SerializeReflected(StringWriter, &Source, Type) &&
                   StringWriter.IsError(),
                   "writer accepted a string larger than its byte limit"))
            return false;

        // Reader-side limits must reject otherwise valid payloads as well.
        TArray<uint8_t> ValidBytes;
        FMemoryWriter ValidWriter(ValidBytes);
        if (!SerializeReflected(ValidWriter, &Source, Type) || ValidWriter.IsError())
            return Check(false, "could not create a valid resource-limit fixture");

        FMemoryReader ContainerReader(ValidBytes);
        ContainerReader.SetMaxContainerElements(1);
        FTestPayload ContainerLoaded;
        if (!Check(!SerializeReflected(ContainerReader, &ContainerLoaded, Type) &&
                   ContainerReader.IsError(),
                   "reader accepted a container larger than its element limit"))
            return false;

        FMemoryReader BoundedStringReader(ValidBytes);
        BoundedStringReader.SetMaxStringBytes(4);
        FTestPayload BoundedStringLoaded;
        return Check(!SerializeReflected(BoundedStringReader, &BoundedStringLoaded, Type) &&
                     BoundedStringReader.IsError(),
                     "reader accepted a string larger than its byte limit");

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
        if (!Check(!Reader.IsError() && Reader.IsAtEnd() &&
                   LoadedLong == LongValue &&
                   LoadedWideCharacter == WideCharacter,
                   "canonical integer widths did not round-trip"))
            return false;

        // Windows wchar_t is 16-bit while its canonical wire representation is
        // 32-bit. Reject values that cannot be represented without modifying the
        // destination. Other platforms with 32-bit wchar_t have no narrower range.
        if constexpr (sizeof(wchar_t) < sizeof(uint32_t))
        {
            TArray<uint8_t> OutOfRangeBytes;
            FMemoryWriter OutOfRangeWriter(OutOfRangeBytes);
            if constexpr (std::is_signed_v<wchar_t>)
            {
                const int32_t OutOfRangeValue =
                    static_cast<int32_t>(std::numeric_limits<wchar_t>::max()) + 1;
                OutOfRangeWriter << const_cast<int32_t&>(OutOfRangeValue);
            }
            else
            {
                const uint32_t OutOfRangeValue =
                    static_cast<uint32_t>(std::numeric_limits<wchar_t>::max()) + 1u;
                OutOfRangeWriter << const_cast<uint32_t&>(OutOfRangeValue);
            }

            wchar_t PreservedValue = L'R';
            FMemoryReader OutOfRangeReader(OutOfRangeBytes);
            OutOfRangeReader << PreservedValue;
            if (!Check(OutOfRangeReader.IsError() && PreservedValue == L'R',
                       "out-of-range wchar_t input was accepted or modified the destination"))
                return false;
        }

        return true;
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
    const FTypeInfoHandle ArchivePurposeType =
        Registry.FindTypeHandle<FTestArchivePurposePayload>();
    if (!Check(static_cast<bool>(ArchivePurposeType),
               "archive-purpose fixture type handle is unavailable"))
        return 1;

    if (!TestCanonicalIntegerWidths() ||
        !TestReflectedRoundTrip(PayloadType) ||
        !TestArchivePurposeFiltering(ArchivePurposeType) ||
        !TestArchiveResourceLimits(PayloadType))
        return 1;

    std::cout << "[SerializationTests] All serialization regressions passed.\n";
    return 0;
}
