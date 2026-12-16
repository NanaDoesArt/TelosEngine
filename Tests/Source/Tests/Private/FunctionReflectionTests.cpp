#include "Tests.h"
#include "FunctionReflectionTests.h"
#include "FunctionReflectionShared.h"

#include "Containers/String.h"
#include "Object/Object.h"
#include "Object/ObjectRegistry.h"
#include "CodeGeneration.h"
#include "FunctionInvocation.h"
#include "ReflectionRegistry.h"
#include "TypeInspection.h"
#include "TypeRegistration.h"

#include <cstdint>
#include <stdexcept>

namespace FunctionReflectionTest
{
    // ==========================================================================
    // Value types. FPad is deliberately not polymorphic: a call that lands on the wrong
    // subobject then modifies Pad instead of corrupting a vtable, so the failure is a clean
    // check and not a crash.
    // ==========================================================================

    struct FPad
    {
        int32_t Pad[4] = {};
    };

    struct FCounter
    {
        int32_t Count = 0;

        void Increment() { ++Count; }
        int32_t GetCount() const { return Count; }
    };

    // Registered later in the suite, to prove a function parameter resolves after the fact.
    struct FPayload
    {
        int32_t Value = 0;
    };

    // Inherits FCounter from a base that does NOT sit at offset zero.
    struct FFnPlayer : FPad, FCounter
    {
        float Health = 100.0f;
        int32_t Last = 0;
        FString Name = "Telos";

        void ApplyDamage(float Amount) { Health -= Amount; }
        float GetHealth() const { return Health; }
        int32_t Add(int32_t A, int32_t B) const { return A + B; }
        const FString& GetName() const { return Name; }
        FString MakeLabel(const FString& Prefix) const { return Prefix + Name; }
        void SetPayload(const FPayload& Payload) { Last = Payload.Value; }
        void Fill(float& Out) const { Out = Health; }
        FFnPlayer* Self() { return this; }
        void TakeRvalue(FString&&) {}
        void Quiet() noexcept {}
    };

    struct FDupNames
    {
        void First() {}
        void Second() {}
    };

    // Code generation and inspection fixtures.
    struct FEmitSample
    {
        float Health = 100.0f;

        void ApplyDamage(float Amount) { Health -= Amount; }
        float GetHealth() const { return Health; }
        void Reset() { Health = 100.0f; }
        void Consume(FString&&) {}
        using FCallback = void(*)();
        void ConsumeCallback(FCallback&) {}
    };

    struct FEmitOverloaded
    {
        int32_t Scale(int32_t Value) const { return Value; }
        float Scale(float Value) const { return Value; }
    };

    struct FEmitReference
    {
        RObject* Target = nullptr;
        void Touch() {}
    };

    // Overloads registered with the signature-carrying macro. The signature is what makes
    // code generation unambiguous even when only one member of the overload set is reflected.
    struct FEmitOverloadSample
    {
        int32_t Scale(int32_t Value) const { return Value; }
        float Scale(float Value) const { return Value; }
    };

    struct FEmitThisClassOverload
    {
        using ThisClass = FEmitThisClassOverload;
        int32_t Scale(int32_t Value) const { return Value; }
        RREFLECT_FUNCTION_OVERLOAD(Scale, "ScaleInt", int32_t (ThisClass::*)(int32_t) const);
    };

    struct FEmitGeneratedOverloadCompile
    {
        int32_t Scale(int32_t Value) const { return Value; }
    };

    // Argument shape: a pointer value and the value it points at share one reflected value
    // type, so invocation has to validate the representation, not only the type name.
    struct FArgumentShape
    {
        int32_t Value = 0;

        void SetPointer(int32_t* P) { Value = P ? *P : -1; }
        void SetConstPointer(const int32_t* P) { Value = P ? *P : -1; }
        void SetValue(int32_t V) { Value = V; }
        void SetMutableReference(int32_t& V) { V += 1; Value = V; }
        void SetConstReference(const int32_t& V) { Value = V; }
    };

    struct FPointerReferenceShape
    {
        int32_t Replacement = 42;
        const int32_t ConstReplacement = 99;
        int32_t Observed = 0;
        void Rebind(int32_t*& Value) { Value = &Replacement; }
        void ReadFixed(int32_t* const& Value) { Observed = Value ? *Value : -1; }
        void RebindConstPointee(const int32_t*& Value)
        {
            Value = &ConstReplacement;
            Observed = Value ? *Value : -1;
        }
    };

    // Descriptor validation fixtures. FInvalidFunctionType never registers; each invalid
    // descriptor is rejected before it can enter the table.
    struct FInvalidFunctionType
    {
        int32_t Value = 0;
    };

    struct FVoidPointerFunctionType
    {
        int32_t Value = 0;
    };

    // Throwing implementations: the invoker must contain them at the boundary.
    struct FThrowingFunctions
    {
        int32_t Calls = 0;

        int32_t ThrowValue() { ++Calls; throw std::runtime_error("reflected throw"); }
        void ThrowVoid() { ++Calls; throw 42; }
        int32_t AddOne(int32_t Value) const { return Value + 1; }
    };

    // ==========================================================================
    // Engine objects. These register when the module loads; the suite then looks at what
    // RegisterClass<T>() built from the in-class RREFLECT_FUNCTION list.
    // ==========================================================================

    class FTestFunctionObject : public RObject
    {
        RCLASS_LEGACY(FTestFunctionObject)
    public:
        FTestFunctionObject() = default;

        float Health = 100.0f;

        void ApplyDamage(float Amount) { Health -= Amount; }
        float GetHealth() const { return Health; }
        int32_t Scale(int32_t Value) const { return Value * 2; }
        float Scale(float Value) const { return Value * 3.0f; }

        RREFLECT_FUNCTION(ApplyDamage);
        RREFLECT_FUNCTION(GetHealth);
        RREFLECT_FUNCTION_OVERLOAD(Scale, "ScaleInt", int32_t (ThisClass::*)(int32_t) const);
        RREFLECT_FUNCTION_OVERLOAD(Scale, "ScaleFloat", float (ThisClass::*)(float) const);
    };

    class FTestFunctionChild : public FTestFunctionObject
    {
        RCLASS_LEGACY(FTestFunctionChild)
    public:
        FTestFunctionChild() = default;

        int32_t Armor = 5;
        int32_t GetArmor() const { return Armor; }

        RREFLECT_FUNCTION(GetArmor);
    };

    REGISTER_OBJECT_CLASS(FTestFunctionObject)
    REGISTER_OBJECT_CLASS(FTestFunctionChild)
}

#define FUNCTION_STRINGIFY_IMPL(Value) #Value
#define FUNCTION_STRINGIFY(Value) FUNCTION_STRINGIFY_IMPL(Value)
#define FUNCTION_CHECK(Expression) \
    Verify((Expression), #Expression, "FunctionReflectionTests.cpp:" FUNCTION_STRINGIFY(__LINE__))

void RunFunctionReflectionTests(FReflectionVerifyCheck Verify)
{
    using namespace FunctionReflectionTest;

    FReflectionRegistry& Registry = FReflectionRegistry::Get();
    const int32_t InitialTypeCount = Registry.GetRegisteredTypeCount();
    const int32_t UnresolvedBefore = Registry.CountUnresolvedFunctionTypes();

    const FArgumentList NoArguments;

    // ---- Description: the compiler's view of the signature ---------------------
    const FFunctionInfo Damage = RREFLECT_FUNCTION_PARAMETERS(FFnPlayer, ApplyDamage, "ApplyDamage", "Amount");
    FUNCTION_CHECK(Damage.Name == "ApplyDamage");
    FUNCTION_CHECK(Damage.SourceOwnerName == "FFnPlayer");
    FUNCTION_CHECK(Damage.SourceFunctionName == "ApplyDamage");
    FUNCTION_CHECK(Damage.bReturnsVoid && Damage.ReturnTypeName == nullptr);
    FUNCTION_CHECK(!Damage.bIsConst);
    FUNCTION_CHECK(Damage.Parameters.Num() == 1);
    FUNCTION_CHECK(Damage.Parameters[0].Name == "Amount");
    FUNCTION_CHECK(Damage.Parameters[0].TypeName == QualifiedTypeName<float>());
    FUNCTION_CHECK(!Damage.Parameters[0].bIsReference && !Damage.Parameters[0].bIsPointer);
    FUNCTION_CHECK(Damage.IsInvokable());
    FUNCTION_CHECK(Damage.FindParameter("Amount") == &Damage.Parameters[0]);
    FUNCTION_CHECK(Damage.FindParameter("Missing") == nullptr);

    const FFunctionInfo GetHealth = RREFLECT_FUNCTION(FFnPlayer, GetHealth);
    FUNCTION_CHECK(GetHealth.bIsConst && !GetHealth.bReturnsVoid);
    FUNCTION_CHECK(GetHealth.ReturnTypeName == QualifiedTypeName<float>());
    FUNCTION_CHECK(GetHealth.Parameters.Num() == 0);

    const FFunctionInfo GetName = RREFLECT_FUNCTION(FFnPlayer, GetName);
    FUNCTION_CHECK(GetName.bReturnsReference && GetName.bReturnsConst && !GetName.bReturnsPointer);

    const FFunctionInfo Self = RREFLECT_FUNCTION(FFnPlayer, Self);
    FUNCTION_CHECK(Self.bReturnsPointer && !Self.bReturnsConst);
    FUNCTION_CHECK(Self.IsInvokable());

    const FFunctionInfo Fill = RREFLECT_FUNCTION(FFnPlayer, Fill);
    FUNCTION_CHECK(Fill.Parameters[0].bIsReference && !Fill.Parameters[0].bIsConst);
    FUNCTION_CHECK(Fill.IsInvokable());

    const FFunctionInfo TakeRvalue = RREFLECT_FUNCTION(FFnPlayer, TakeRvalue);
    FUNCTION_CHECK(TakeRvalue.Parameters.Num() == 1 && TakeRvalue.Parameters[0].bIsRValueReference);
    FUNCTION_CHECK(!TakeRvalue.IsInvokable());   // described, not invokable

    const FFunctionInfo Quiet = RREFLECT_FUNCTION(FFnPlayer, Quiet);
    FUNCTION_CHECK(Quiet.IsInvokable());

    // ---- Invocation: values, references, pointers ------------------------------
    FFnPlayer Player;
    FReturnValue NoReturn;

    {
        float Amount = 25.0f;
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(Amount));
        FUNCTION_CHECK(Damage.Call(&Player, Arguments, NoReturn));
        FUNCTION_CHECK(Player.Health == 75.0f);
    }

    {
        float Result = 0.0f;
        FReturnValue Return;
        Return.Data = &Result;
        FUNCTION_CHECK(GetHealth.Call(&Player, NoArguments, Return));
        FUNCTION_CHECK(Return.bConstructed);
        FUNCTION_CHECK(Result == 75.0f);
    }

    {
        const FFunctionInfo Add = RREFLECT_FUNCTION(FFnPlayer, Add);
        int32_t A = 2;
        int32_t B = 3;
        int32_t Sum = 0;
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(A));
        Arguments.Add(MakeArgument(B));
        FReturnValue Return;
        Return.Data = &Sum;
        FUNCTION_CHECK(Add.Call(&Player, Arguments, Return));
        FUNCTION_CHECK(Sum == 5);
    }

    {
        // const T& return: the invoker writes the address of the referred object.
        const void* Referred = nullptr;
        FReturnValue Return;
        Return.Data = &Referred;
        FUNCTION_CHECK(GetName.Call(&Player, NoArguments, Return));
        FUNCTION_CHECK(!Return.bConstructed);
        FUNCTION_CHECK(Referred == &Player.Name);
    }

    {
        // T* return.
        FFnPlayer* Pointer = nullptr;
        FReturnValue Return;
        Return.Data = &Pointer;
        FUNCTION_CHECK(Self.Call(&Player, NoArguments, Return));
        FUNCTION_CHECK(Pointer == &Player);
    }

    {
        // const T& parameter, value return built into caller storage and destroyed through the
        // registered type's own operations.
        const FFunctionInfo MakeLabel = RREFLECT_FUNCTION(FFnPlayer, MakeLabel);
        FString Prefix = "Hi-";
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(Prefix));

        alignas(FString) unsigned char Storage[sizeof(FString)];
        FReturnValue Return;
        Return.Data = Storage;
        FUNCTION_CHECK(MakeLabel.Call(&Player, Arguments, Return));
        FUNCTION_CHECK(Return.bConstructed);
        FUNCTION_CHECK(*reinterpret_cast<FString*>(Storage) == "Hi-Telos");

        const FTypeInfo* StringType = Registry.FindType<FString>();
        FUNCTION_CHECK(StringType != nullptr && StringType->Operations.Destruct != nullptr);
        StringType->Operations.Destruct(Storage);
    }

    {
        // A return slot that still reports a constructed value is refused, not overwritten.
        // The checked release helper destroys the value before making the slot reusable.
        alignas(FString) unsigned char Storage[sizeof(FString)];
        FReturnValue Return;
        Return.Data = Storage;

        FString Prefix = "Hi-";
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(Prefix));
        const FFunctionInfo MakeLabel = RREFLECT_FUNCTION(FFnPlayer, MakeLabel);

        FUNCTION_CHECK(MakeLabel.Call(&Player, Arguments, Return));
        FUNCTION_CHECK(Return.bConstructed);
        FUNCTION_CHECK(!MakeLabel.Call(&Player, Arguments, Return));   // would double-construct

        const FTypeInfo* StringType = Registry.FindType<FString>();
        FUNCTION_CHECK(StringType != nullptr && StringType->Operations.Destruct != nullptr);
        int32_t WrongArgument = 17;
        FArgumentList WrongArguments;
        WrongArguments.Add(MakeArgument(WrongArgument));
        FUNCTION_CHECK(!MakeLabel.Call(&Player, WrongArguments, Return));
        FUNCTION_CHECK(Return.bConstructed); // failed calls preserve the live result
        FUNCTION_CHECK(!MakeLabel.DestroyReturnValue(Return, *Registry.FindType<float>()));
        FUNCTION_CHECK(Return.bConstructed);
        FFunctionInfo MismatchedResolvedType = MakeLabel;
        MismatchedResolvedType.ReturnType = Registry.FindType<float>();
        FUNCTION_CHECK(!MismatchedResolvedType.DestroyReturnValue(Return));
        FUNCTION_CHECK(Return.bConstructed);
        FUNCTION_CHECK(MakeLabel.DestroyReturnValue(Return)); // resolves ReturnTypeName through the registry
        FUNCTION_CHECK(!Return.bConstructed);
        FUNCTION_CHECK(MakeLabel.Call(&Player, Arguments, Return));
        FUNCTION_CHECK(Return.bConstructed);
        FUNCTION_CHECK(MakeLabel.DestroyReturnValue(Return, *StringType));
        FUNCTION_CHECK(!Return.bConstructed);

        // A void function does not clear a dirty slot by itself: the sticky flag is a hard
        // stop until the caller releases the value and resets.
        float Amount = 1.0f;
        FArgumentList DamageArguments;
        DamageArguments.Add(MakeArgument(Amount));
        Return.bConstructed = true;
        FUNCTION_CHECK(!Damage.Call(&Player, DamageArguments, Return));
        Return.Reset();
        FUNCTION_CHECK(Damage.Call(&Player, DamageArguments, Return));
        FUNCTION_CHECK(!Return.bConstructed);
    }

    {
        // Non-const T& parameter: the callee writes through the caller's object.
        float Out = 0.0f;
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(Out));
        FUNCTION_CHECK(Fill.Call(&Player, Arguments, NoReturn));
        FUNCTION_CHECK(Out == Player.Health);
    }

    FUNCTION_CHECK(Quiet.Call(&Player, NoArguments, NoReturn));

    // ---- A function declared on a base that is not at offset zero --------------
    {
        const FFunctionInfo Increment = RREFLECT_FUNCTION(FFnPlayer, Increment);
        const FFunctionInfo GetCount = RREFLECT_FUNCTION(FFnPlayer, GetCount);

        FFnPlayer Other;
        // Precondition of the check: the base subobject really sits away from the owner.
        FUNCTION_CHECK(static_cast<void*>(static_cast<FCounter*>(&Other)) != static_cast<void*>(&Other));

        FUNCTION_CHECK(Increment.Call(&Other, NoArguments, NoReturn));
        FUNCTION_CHECK(Other.Count == 1);    // reached FCounter::Count ...
        FUNCTION_CHECK(Other.Pad[0] == 0);   // ... and not the first base's storage

        int32_t Count = 0;
        FReturnValue Return;
        Return.Data = &Count;
        const FFnPlayer* ConstOther = &Other;
        FUNCTION_CHECK(GetCount.CallConst(ConstOther, NoArguments, Return));
        FUNCTION_CHECK(Count == 1);
    }

    // ---- Argument validation ---------------------------------------------------
    {
        const float HealthBefore = Player.Health;
        double Wrong = 1.0 / 3.0;

        // No type at all: refused, not reinterpreted as a float.
        FArgumentList Untyped;
        Untyped.Add(nullptr, &Wrong);
        FUNCTION_CHECK(!Damage.Call(&Player, Untyped, NoReturn));

        // The wrong type: refused.
        FArgumentList WrongTyped;
        WrongTyped.Add(MakeArgument(Wrong));
        FUNCTION_CHECK(MakeArgument(Wrong).Type == Registry.FindType<double>());
        FUNCTION_CHECK(!Damage.Call(&Player, WrongTyped, NoReturn));
        FUNCTION_CHECK(Player.Health == HealthBefore);

        // Count, instance and storage.
        float Amount = 1.0f;
        FArgumentList Good;
        Good.Add(MakeArgument(Amount));
        FUNCTION_CHECK(!Damage.Call(&Player, NoArguments, NoReturn));
        FUNCTION_CHECK(!Damage.Call(nullptr, Good, NoReturn));
        FUNCTION_CHECK(!GetHealth.Call(&Player, NoArguments, NoReturn));   // value return needs storage

        // A type that is not registered yet produces no Type, so the call is refused.
        const FFunctionInfo SetPayload = RREFLECT_FUNCTION(FFnPlayer, SetPayload);
        FPayload Payload;
        Payload.Value = 7;
        FArgumentList PayloadArguments;
        PayloadArguments.Add(MakeArgument(Payload));
        FUNCTION_CHECK(MakeArgument(Payload).Type == nullptr);
        FUNCTION_CHECK(!SetPayload.Call(&Player, PayloadArguments, NoReturn));
    }

    // ---- Argument shape: value, reference, pointer, and constness ---------------
    {
        const FFunctionInfo SetPointer = RREFLECT_FUNCTION(FArgumentShape, SetPointer);
        const FFunctionInfo SetConstPointer = RREFLECT_FUNCTION(FArgumentShape, SetConstPointer);
        const FFunctionInfo SetValue = RREFLECT_FUNCTION(FArgumentShape, SetValue);
        const FFunctionInfo SetMutableReference = RREFLECT_FUNCTION(FArgumentShape, SetMutableReference);
        const FFunctionInfo SetConstReference = RREFLECT_FUNCTION(FArgumentShape, SetConstReference);

        FArgumentShape Target;
        int32_t IntValue = 7;
        int32_t* Pointer = &IntValue;
        const int32_t* ConstPointer = &IntValue;

        // Pointer storage is required by a pointer parameter, and accepted.
        FArgumentList PointerArgument;
        PointerArgument.Add(MakeArgument(Pointer));
        FUNCTION_CHECK(MakeArgument(Pointer).Kind == EArgumentKind::Pointer);
        FUNCTION_CHECK(MakeArgument(Pointer).Type == Registry.FindType<int32_t>());
        FUNCTION_CHECK(SetPointer.Call(&Target, PointerArgument, NoReturn));
        FUNCTION_CHECK(Target.Value == 7);

        // A const pointee cannot bind to a mutable pointer parameter.
        FArgumentList ConstPointerArgument;
        ConstPointerArgument.Add(MakeArgument(ConstPointer));
        FUNCTION_CHECK(MakeArgument(ConstPointer).bIsConst);
        FUNCTION_CHECK(!SetPointer.Call(&Target, ConstPointerArgument, NoReturn));
        FUNCTION_CHECK(SetConstPointer.Call(&Target, ConstPointerArgument, NoReturn));

        // The value itself (reference storage) is rejected for a pointer parameter: it must not
        // be read as if its first bytes were a pointer.
        FArgumentList ValueAsPointer;
        ValueAsPointer.Add(MakeArgument(IntValue));
        FUNCTION_CHECK(!SetPointer.Call(&Target, ValueAsPointer, NoReturn));

        // A pointer is not an ordinary value either.
        FArgumentList PointerAsValue;
        PointerAsValue.Add(MakeArgument(Pointer));
        FUNCTION_CHECK(!SetValue.Call(&Target, PointerAsValue, NoReturn));

        // Value parameters accept reference storage because the invoker copies the value.
        FArgumentList ValueArgument;
        ValueArgument.Add(MakeArgument(IntValue));
        FUNCTION_CHECK(SetValue.Call(&Target, ValueArgument, NoReturn));
        FUNCTION_CHECK(Target.Value == 7);

        // Mutable reference storage is required to write back through a T& parameter.
        int32_t Mutable = 10;
        FArgumentList MutableArgument;
        MutableArgument.Add(MakeArgument(Mutable));
        FUNCTION_CHECK(MakeArgument(Mutable).Kind == EArgumentKind::Reference);
        FUNCTION_CHECK(!MakeArgument(Mutable).bIsConst);
        FUNCTION_CHECK(SetMutableReference.Call(&Target, MutableArgument, NoReturn));
        FUNCTION_CHECK(Mutable == 11 && Target.Value == 11);

        // A genuinely const object cannot be passed to a mutable reference parameter.
        const int32_t ConstValue = 20;
        FArgumentList ConstValueArgument;
        ConstValueArgument.Add(MakeArgument(ConstValue));
        FUNCTION_CHECK(MakeArgument(ConstValue).bIsConst);
        FUNCTION_CHECK(!SetMutableReference.Call(&Target, ConstValueArgument, NoReturn));
        FUNCTION_CHECK(SetConstReference.Call(&Target, ConstValueArgument, NoReturn));
        FUNCTION_CHECK(ConstValue == 20);
    }

    // ---- Reference-to-pointer parameters --------------------------------------
    {
        FUNCTION_CHECK(RREFLECT_TYPE_WITH_MEMBERS(
            FPointerReferenceShape, "Tests_Tests", ETypeKind::Struct,
            RREFLECT_FUNCTION_PARAMETERS(FPointerReferenceShape, Rebind, "Rebind", "Value"),
            RREFLECT_FUNCTION_PARAMETERS(FPointerReferenceShape, ReadFixed, "ReadFixed", "Value"),
            RREFLECT_FUNCTION_PARAMETERS(FPointerReferenceShape, RebindConstPointee, "RebindConstPointee", "Value")) == ETypeRegistrationResult::Registered);

        const FTypeInfo* Type = Registry.FindType<FPointerReferenceShape>();
        FUNCTION_CHECK(Type != nullptr);
        const FFunctionInfo* Rebind = Type->FindFunction("Rebind");
        const FFunctionInfo* ReadFixed = Type->FindFunction("ReadFixed");
        const FFunctionInfo* RebindConstPointee = Type->FindFunction("RebindConstPointee");
        FUNCTION_CHECK(Rebind && ReadFixed && RebindConstPointee);
        FUNCTION_CHECK(Rebind->Parameters[0].bIsPointer && Rebind->Parameters[0].bIsReference);
        FUNCTION_CHECK(!Rebind->Parameters[0].bIsPointerConst && !Rebind->Parameters[0].bIsConst);
        FUNCTION_CHECK(ReadFixed->Parameters[0].bIsPointerConst && !ReadFixed->Parameters[0].bIsConst);
        FUNCTION_CHECK(ReflectionInspection::Describe(*Type).Contains("int* const& Value"));
        FUNCTION_CHECK(!RebindConstPointee->Parameters[0].bIsPointerConst && RebindConstPointee->Parameters[0].bIsConst);
        FUNCTION_CHECK(Rebind->IsInvokable() && ReadFixed->IsInvokable() && RebindConstPointee->IsInvokable());

        FPointerReferenceShape Target;
        int32_t Initial = 7;
        int32_t* MutablePointer = &Initial;
        FArgumentList MutablePointerArgument;
        MutablePointerArgument.Add(MakeArgument(MutablePointer));
        FUNCTION_CHECK(Rebind->Call(&Target, MutablePointerArgument, NoReturn));
        FUNCTION_CHECK(MutablePointer == &Target.Replacement);

        int32_t* const FixedPointer = &Initial;
        FArgumentList FixedPointerArgument;
        FixedPointerArgument.Add(MakeArgument(FixedPointer));
        FUNCTION_CHECK(MakeArgument(FixedPointer).bIsPointerConst);
        FUNCTION_CHECK(!Rebind->Call(&Target, FixedPointerArgument, NoReturn));
        FUNCTION_CHECK(ReadFixed->Call(&Target, FixedPointerArgument, NoReturn));
        FUNCTION_CHECK(Target.Observed == Initial);

        const int32_t* PointerToConst = &Initial;
        FArgumentList PointerToConstArgument;
        PointerToConstArgument.Add(MakeArgument(PointerToConst));
        FUNCTION_CHECK(MakeArgument(PointerToConst).bIsConst);
        FUNCTION_CHECK(!Rebind->Call(&Target, PointerToConstArgument, NoReturn));
        // A mutable int* variable cannot bind to const int*&: the callee could store a
        // pointer-to-const into storage whose declared type is int*.
        FUNCTION_CHECK(!RebindConstPointee->Call(&Target, MutablePointerArgument, NoReturn));
        FUNCTION_CHECK(RebindConstPointee->Call(&Target, PointerToConstArgument, NoReturn));
        FUNCTION_CHECK(PointerToConst == &Target.ConstReplacement);
        FUNCTION_CHECK(Target.Observed == Target.ConstReplacement);
        FUNCTION_CHECK(Registry.UnregisterType<FPointerReferenceShape>("Tests_Tests"));
    }

    // ---- Checked wrappers ------------------------------------------------------
    {
        float Amount = 1.0f;
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(Amount));

        const FFnPlayer* ConstPlayer = &Player;
        FUNCTION_CHECK(!Damage.CallConst(ConstPlayer, Arguments, NoReturn));   // non-const function
        FUNCTION_CHECK(!TakeRvalue.Call(&Player, NoArguments, NoReturn));      // described, not invokable
    }

    // ---- Exceptions stay behind the type-erased boundary -----------------------
    {
        const FFunctionInfo ThrowValue = RREFLECT_FUNCTION(FThrowingFunctions, ThrowValue);
        const FFunctionInfo ThrowVoid = RREFLECT_FUNCTION(FThrowingFunctions, ThrowVoid);
        const FFunctionInfo AddOne = RREFLECT_FUNCTION(FThrowingFunctions, AddOne);

        FThrowingFunctions Target;
        int32_t Result = 0;
        FReturnValue Return;
        Return.Data = &Result;

        // A value-returning throw reports failure and constructs nothing in the slot, so the
        // caller does not believe it owns an object it would have to destroy.
        FUNCTION_CHECK(!ThrowValue.Call(&Target, NoArguments, Return));
        FUNCTION_CHECK(Target.Calls == 1);
        FUNCTION_CHECK(!Return.bConstructed);

        // A void function that throws is contained the same way.
        FUNCTION_CHECK(!ThrowVoid.Call(&Target, NoArguments, NoReturn));
        FUNCTION_CHECK(Target.Calls == 2);

        // The boundary remains usable after a throw: the same slot accepts the next result.
        int32_t Value = 4;
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(Value));
        FUNCTION_CHECK(AddOne.Call(&Target, Arguments, Return));
        FUNCTION_CHECK(Result == 5);
        FUNCTION_CHECK(Return.bConstructed);
        FUNCTION_CHECK(AddOne.DestroyReturnValue(Return, *Registry.FindType<int32_t>()));
        FUNCTION_CHECK(!Return.bConstructed);
    }

    // ---- Registration with functions, resolution and teardown order -------------
    FUNCTION_CHECK(RREFLECT_TYPE_WITH_MEMBERS(
        FFnPlayer,
        "Tests_Tests",
        ETypeKind::Struct,
        RREFLECT_FUNCTION(FFnPlayer, ApplyDamage),
        RREFLECT_FUNCTION(FFnPlayer, GetHealth),
        RREFLECT_FUNCTION(FFnPlayer, Increment),
        RREFLECT_FUNCTION(FFnPlayer, SetPayload)) == ETypeRegistrationResult::Registered);

    const FTypeInfo* PlayerType = Registry.FindType<FFnPlayer>();
    FUNCTION_CHECK(PlayerType != nullptr);
    FUNCTION_CHECK(PlayerType->Functions.Num() == 4);
    FUNCTION_CHECK(PlayerType->FindFunction("GetHealth") != nullptr);
    FUNCTION_CHECK(PlayerType->FindFunction("Missing") == nullptr);
    FUNCTION_CHECK(PlayerType->FindFunction("GetHealth")->ReturnType == Registry.FindType<float>());

    {
        // Called through the registry-owned descriptor, as a consumer would.
        float Amount = 5.0f;
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(Amount));
        FFnPlayer Target;
        FUNCTION_CHECK(PlayerType->FindFunction("ApplyDamage")->Call(Registry.FindTypeHandle<FFnPlayer>(), &Target, Arguments, NoReturn));
        FUNCTION_CHECK(Target.Health == 95.0f);
    }

    // FPayload is not registered yet: its parameter waits, like a property of an unknown type.
    const FFunctionInfo* RegisteredSetPayload = PlayerType->FindFunction("SetPayload");
    FUNCTION_CHECK(RegisteredSetPayload != nullptr);
    FUNCTION_CHECK(RegisteredSetPayload->Parameters[0].Type == nullptr);
    FUNCTION_CHECK(Registry.CountUnresolvedFunctionTypes() == UnresolvedBefore + 1);

    {
        // Inspection says so too, on the function line that names the missing type.
        const FString Text = ReflectionInspection::Describe(*PlayerType);
        FUNCTION_CHECK(Text.Contains("function ApplyDamage(float) -> void invokable true"));
        FUNCTION_CHECK(Text.Contains("function GetHealth() const -> float invokable true"));
        FUNCTION_CHECK(Text.Contains("function Increment() -> void invokable true"));
        FUNCTION_CHECK(Text.Contains("function SetPayload(const FunctionReflectionTest::FPayload&) -> void invokable true unresolved 1"));
    }

    FUNCTION_CHECK(Registry.RegisterType<FPayload>("Tests_Tests", ETypeKind::Struct) == ETypeRegistrationResult::Registered);
    FUNCTION_CHECK(RegisteredSetPayload->Parameters[0].Type == Registry.FindType<FPayload>());
    FUNCTION_CHECK(Registry.CountUnresolvedFunctionTypes() == UnresolvedBefore);
    FUNCTION_CHECK(!ReflectionInspection::Describe(*PlayerType).Contains("unresolved"));
    FUNCTION_CHECK(ReflectionInspection::Describe(*PlayerType).Contains(
        "function SetPayload(const FunctionReflectionTest::FPayload&) -> void invokable true"));

    {
        // With the type registered, the same call now goes through.
        FPayload Payload;
        Payload.Value = 7;
        FArgumentList Arguments;
        Arguments.Add(MakeArgument(Payload));
        FFnPlayer Target;
        FUNCTION_CHECK(MakeArgument(Payload).Type == Registry.FindType<FPayload>());
        FUNCTION_CHECK(RegisteredSetPayload->Call(Registry.FindTypeHandle<FFnPlayer>(), &Target, Arguments, NoReturn));
        FUNCTION_CHECK(Target.Last == 7);
    }

    // ---- Duplicate registrations: signatures must agree -------------------------
    {
        FTypeInfo Same = *PlayerType;
        FUNCTION_CHECK(Registry.RegisterType(Same) == ETypeRegistrationResult::AlreadyRegistered);

        FTypeInfo FewerFunctions = *PlayerType;
        FewerFunctions.Functions.RemoveAt(0);
        FUNCTION_CHECK(Registry.RegisterType(FewerFunctions) == ETypeRegistrationResult::Failed);

        FTypeInfo OtherSignature = *PlayerType;
        OtherSignature.Functions[0] = MakeFunction<FFnPlayer, &FFnPlayer::GetHealth>("ApplyDamage", "FFnPlayer", "GetHealth");
        FUNCTION_CHECK(Registry.RegisterType(OtherSignature) == ETypeRegistrationResult::Failed);

        // Capabilities are part of the contract even though each module's operation pointers
        // differ. Dropping one must be detected, not silently inherited from the first module.
        FTypeInfo FewerOperations = *PlayerType;
        FewerOperations.Operations.Copy = nullptr;
        FUNCTION_CHECK(Registry.RegisterType(FewerOperations) == ETypeRegistrationResult::Failed);

        // The rejected descriptors did not replace the original.
        FTypeInfo DifferentSource = *PlayerType;
        DifferentSource.Functions[0].SourceFunctionName = "DifferentSourceFunction";
        FUNCTION_CHECK(Registry.RegisterType(DifferentSource) == ETypeRegistrationResult::Failed);

        FUNCTION_CHECK(Registry.FindType<FFnPlayer>() == PlayerType);
        FUNCTION_CHECK(PlayerType->Functions.Num() == 4);
        FUNCTION_CHECK(PlayerType->Operations.Copy != nullptr);
    }

    // ---- Validation: names are the lookup key -----------------------------------
    {
        const ETypeRegistrationResult Duplicate = RegisterReflectedType<FDupNames>(
            "Tests_Tests",
            ETypeKind::Struct,
            "FDupNames",
            MakeFunction<FDupNames, &FDupNames::First>("Same", "FDupNames", "First"),
            MakeFunction<FDupNames, &FDupNames::Second>("Same", "FDupNames", "Second"));
        FUNCTION_CHECK(Duplicate == ETypeRegistrationResult::Failed);
        FUNCTION_CHECK(Registry.FindType<FDupNames>() == nullptr);

        const ETypeRegistrationResult Unnamed = RegisterReflectedType<FDupNames>(
            "Tests_Tests",
            ETypeKind::Struct,
            "FDupNames",
            MakeFunction<FDupNames, &FDupNames::First>("", "FDupNames", "First"));
        FUNCTION_CHECK(Unnamed == ETypeRegistrationResult::Failed);
    }

    // ---- Validation: every function invariant, including hand-built descriptors ----
    {
        auto RegisterInvalid = [&](const FFunctionInfo& Function)
        {
            return RegisterReflectedType<FInvalidFunctionType>(
                "Tests_Tests",
                ETypeKind::Struct,
                "FInvalidFunctionType",
                Function);
        };

        FFunctionInfo NoName;
        NoName.bReturnsVoid = true;
        FUNCTION_CHECK(RegisterInvalid(NoName) == ETypeRegistrationResult::Failed);

        FFunctionInfo VoidWithReturnType;
        VoidWithReturnType.Name = "VoidWithReturnType";
        VoidWithReturnType.bReturnsVoid = true;
        VoidWithReturnType.ReturnTypeName = QualifiedTypeName<int32_t>();
        FUNCTION_CHECK(RegisterInvalid(VoidWithReturnType) == ETypeRegistrationResult::Failed);

        FFunctionInfo MissingReturnType;
        MissingReturnType.Name = "MissingReturnType";
        FUNCTION_CHECK(RegisterInvalid(MissingReturnType) == ETypeRegistrationResult::Failed);

        FFunctionInfo MismatchedReturnType;
        MismatchedReturnType.Name = "MismatchedReturnType";
        MismatchedReturnType.ReturnTypeName = QualifiedTypeName<int32_t>();
        MismatchedReturnType.ReturnType = Registry.FindType<float>();
        FUNCTION_CHECK(RegisterInvalid(MismatchedReturnType) == ETypeRegistrationResult::Failed);

        FFunctionInfo MismatchedParameterType;
        MismatchedParameterType.Name = "MismatchedParameterType";
        MismatchedParameterType.bReturnsVoid = true;
        FParameterInfo MismatchedParameter;
        MismatchedParameter.TypeName = QualifiedTypeName<int32_t>();
        MismatchedParameter.Type = Registry.FindType<float>();
        MismatchedParameterType.Parameters.Add(MismatchedParameter);
        FUNCTION_CHECK(RegisterInvalid(MismatchedParameterType) == ETypeRegistrationResult::Failed);

        FPropertyInfo MismatchedProperty = MakeProperty<FInvalidFunctionType, &FInvalidFunctionType::Value>("Value");
        MismatchedProperty.Type = Registry.FindType<float>();
        FUNCTION_CHECK(RegisterReflectedType<FInvalidFunctionType>(
            "Tests_Tests", ETypeKind::Struct, "FInvalidFunctionType", MismatchedProperty)
            == ETypeRegistrationResult::Failed);

        FFunctionInfo ReturnShapeConflict;
        ReturnShapeConflict.Name = "ReturnShapeConflict";
        ReturnShapeConflict.bReturnsPointer = true;
        ReturnShapeConflict.bReturnsReference = true;
        ReturnShapeConflict.ReturnTypeName = QualifiedTypeName<int32_t>();
        FUNCTION_CHECK(RegisterInvalid(ReturnShapeConflict) == ETypeRegistrationResult::Failed);

        FFunctionInfo MissingParameterType;
        MissingParameterType.Name = "MissingParameterType";
        MissingParameterType.bReturnsVoid = true;
        MissingParameterType.Parameters.Add(FParameterInfo{});
        FUNCTION_CHECK(RegisterInvalid(MissingParameterType) == ETypeRegistrationResult::Failed);

        // Pointer + reference is a valid shape for T*& / T* const& / const T*&.
        // What is invalid is top-level pointer constness without a pointer-reference.
        FFunctionInfo PointerConstWithoutPointerReference;
        PointerConstWithoutPointerReference.Name = "PointerConstWithoutPointerReference";
        PointerConstWithoutPointerReference.bReturnsVoid = true;
        FParameterInfo InvalidPointerConst;
        InvalidPointerConst.TypeName = QualifiedTypeName<int32_t>();
        InvalidPointerConst.bIsPointerConst = true;
        PointerConstWithoutPointerReference.Parameters.Add(InvalidPointerConst);
        FUNCTION_CHECK(RegisterInvalid(PointerConstWithoutPointerReference) == ETypeRegistrationResult::Failed);

        FFunctionInfo RvalueFlagWithoutReference;
        RvalueFlagWithoutReference.Name = "RvalueFlagWithoutReference";
        RvalueFlagWithoutReference.bReturnsVoid = true;
        FParameterInfo RvalueFlag;
        RvalueFlag.TypeName = QualifiedTypeName<int32_t>();
        RvalueFlag.bIsRValueReference = true;
        RvalueFlagWithoutReference.Parameters.Add(RvalueFlag);
        FUNCTION_CHECK(RegisterInvalid(RvalueFlagWithoutReference) == ETypeRegistrationResult::Failed);

        FFunctionInfo DuplicateParameterNames;
        DuplicateParameterNames.Name = "DuplicateParameterNames";
        DuplicateParameterNames.bReturnsVoid = true;
        FParameterInfo FirstParameter;
        FirstParameter.Name = "Value";
        FirstParameter.TypeName = QualifiedTypeName<int32_t>();
        FParameterInfo SecondParameter;
        SecondParameter.Name = "Value";
        SecondParameter.TypeName = QualifiedTypeName<int32_t>();
        DuplicateParameterNames.Parameters.Add(FirstParameter);
        DuplicateParameterNames.Parameters.Add(SecondParameter);
        FUNCTION_CHECK(RegisterInvalid(DuplicateParameterNames) == ETypeRegistrationResult::Failed);

        // An invokable descriptor cannot also carry an unsupported signature or a reason.
        FFunctionInfo InvokableRvalueParameter =
            MakeFunction<FFnPlayer, &FFnPlayer::ApplyDamage>(
                "ApplyDamage", "FFnPlayer", "ApplyDamage");
        InvokableRvalueParameter.Parameters[0].bIsReference = true;
        InvokableRvalueParameter.Parameters[0].bIsRValueReference = true;
        FUNCTION_CHECK(RegisterInvalid(InvokableRvalueParameter) == ETypeRegistrationResult::Failed);

        FFunctionInfo InvokableWithReason =
            MakeFunction<FFnPlayer, &FFnPlayer::ApplyDamage>(
                "ApplyDamage", "FFnPlayer", "ApplyDamage");
        InvokableWithReason.NonInvokableReason = "contradiction";
        FUNCTION_CHECK(RegisterInvalid(InvokableWithReason) == ETypeRegistrationResult::Failed);

        FUNCTION_CHECK(Registry.FindType<FInvalidFunctionType>() == nullptr);

        // A void* parameter carries no value type identity by design and is valid.
        FFunctionInfo VoidPointerParameter;
        VoidPointerParameter.Name = "VoidPointerParameter";
        VoidPointerParameter.bReturnsVoid = true;
        FParameterInfo VoidPointer;
        VoidPointer.bIsPointer = true;
        VoidPointerParameter.Parameters.Add(VoidPointer);
        FUNCTION_CHECK(RegisterReflectedType<FVoidPointerFunctionType>(
            "Tests_Tests",
            ETypeKind::Struct,
            "FVoidPointerFunctionType",
            VoidPointerParameter) == ETypeRegistrationResult::Registered);
        FUNCTION_CHECK(Registry.UnregisterType<FVoidPointerFunctionType>("Tests_Tests"));
    }

    // ---- Inspection and code generation of functions ----------------------------
    FUNCTION_CHECK(RREFLECT_TYPE_WITH_MEMBERS(
        FEmitSample,
        "Tests_Tests",
        ETypeKind::Struct,
        RREFLECT_PROPERTY(FEmitSample, Health, "Health"),
        RREFLECT_FUNCTION_PARAMETERS(FEmitSample, ApplyDamage, "ApplyDamage", "Amount"),
        RREFLECT_FUNCTION(FEmitSample, GetHealth, "ReadHealth"),
        RREFLECT_FUNCTION(FEmitSample, Reset),
        RREFLECT_FUNCTION(FEmitSample, Consume),
        RREFLECT_FUNCTION(FEmitSample, ConsumeCallback)) == ETypeRegistrationResult::Registered);

    {
        const FTypeInfo* SampleType = Registry.FindType<FEmitSample>();
        FUNCTION_CHECK(SampleType != nullptr);

        // Inspection: parameter names, renamed functions, const, and an unsupported signature.
        const FString Described = ReflectionInspection::Describe(*SampleType);
        FUNCTION_CHECK(Described.Contains("function ApplyDamage(float Amount) -> void invokable true"));
        FUNCTION_CHECK(Described.Contains("function ReadHealth() const -> float invokable true"));
        FUNCTION_CHECK(Described.Contains("function Reset() -> void invokable true"));
        FUNCTION_CHECK(Described.Contains("function Consume(FString&&) -> void invokable false"));
        FUNCTION_CHECK(Described.Contains("function ConsumeCallback(void*&) -> void invokable false"));
        FUNCTION_CHECK(Described.Contains("(rvalue-reference parameter)"));
        FUNCTION_CHECK(Described.Contains("(unsupported pointer-reference parameter)"));
        FUNCTION_CHECK(!Described.Contains("unresolved"));

        // Code generation: the shortest form that reproduces each function, one list, no trailing comma.
        const FString Emitted = ReflectionCodegen::EmitRegistration(*SampleType);
        FUNCTION_CHECK(Emitted.Contains("RREFLECT_TYPE_WITH_MEMBERS(\n    FEmitSample,\n"));
        FUNCTION_CHECK(Emitted.Contains("    ETypeKind::Struct,\n"));
        FUNCTION_CHECK(Emitted.Contains("    RREFLECT_PROPERTY(FEmitSample, Health, \"Health\"),\n"));
        FUNCTION_CHECK(Emitted.Contains("    RREFLECT_FUNCTION_PARAMETERS(FEmitSample, ApplyDamage, \"ApplyDamage\", \"Amount\"),\n"));
        FUNCTION_CHECK(Emitted.Contains("    RREFLECT_FUNCTION(FEmitSample, GetHealth, \"ReadHealth\"),\n"));
        FUNCTION_CHECK(Emitted.Contains("    RREFLECT_FUNCTION(FEmitSample, Reset),\n"));
        FUNCTION_CHECK(Emitted.Contains("    RREFLECT_FUNCTION(FEmitSample, Consume),\n"));
        FUNCTION_CHECK(Emitted.Contains("    RREFLECT_FUNCTION(FEmitSample, ConsumeCallback)\n);"));
        FUNCTION_CHECK(!Emitted.Contains(",\n);"));
        FUNCTION_CHECK(!Emitted.Contains("RREFLECT_TYPE_WITH_PROPERTIES("));
    }

    {
        // A reference property keeps its marking when it is emitted next to a function.
        FUNCTION_CHECK(RREFLECT_TYPE_WITH_MEMBERS(
            FEmitReference,
            "Tests_Tests",
            ETypeKind::Struct,
            RREFLECT_PROPERTY_REF(FEmitReference, Target, "Target"),
            RREFLECT_FUNCTION(FEmitReference, Touch)) == ETypeRegistrationResult::Registered);

        const FString Emitted = ReflectionCodegen::EmitRegistration(*Registry.FindType<FEmitReference>());
        FUNCTION_CHECK(Emitted.Contains("    RREFLECT_PROPERTY_REF(FEmitReference, Target, \"Target\"),\n"));
        FUNCTION_CHECK(!Emitted.Contains("    RREFLECT_PROPERTY(FEmitReference"));
        FUNCTION_CHECK(Emitted.Contains("    RREFLECT_FUNCTION(FEmitReference, Touch)\n);"));
    }

    {
        // The in-class macro captures ThisClass. Generated namespace-scope code must replace it.
        const TArray<FFunctionInfo>& InClassFunctions =
            TClassReflection<FEmitThisClassOverload>::GetFunctions();
        FUNCTION_CHECK(InClassFunctions.Num() == 1);
        FUNCTION_CHECK(InClassFunctions[0].SourceSignature == "int32_t (ThisClass::*)(int32_t) const");
        FUNCTION_CHECK(RegisterReflectedType<FEmitThisClassOverload>(
            "Tests_Tests", ETypeKind::Struct, "FEmitThisClassOverload", InClassFunctions[0])
            == ETypeRegistrationResult::Registered);
        const FString ThisClassEmitted = ReflectionCodegen::EmitRegistration(
            *Registry.FindType<FEmitThisClassOverload>());
        FUNCTION_CHECK(ThisClassEmitted.Contains(
            "RREFLECT_FUNCTION_OVERLOAD_OF(FunctionReflectionTest::FEmitThisClassOverload, Scale, "
            "\"ScaleInt\", int32_t (FunctionReflectionTest::FEmitThisClassOverload::*)(int32_t) const)"));

        // Compile the exact namespace-scope macro form emitted by the generator.
        FUNCTION_CHECK(RREFLECT_TYPE_WITH_MEMBERS(
            FEmitGeneratedOverloadCompile, "Tests_Tests", ETypeKind::Struct,
            RREFLECT_FUNCTION_OVERLOAD_OF(FEmitGeneratedOverloadCompile, Scale, "ScaleInt",
                int32_t (FEmitGeneratedOverloadCompile::*)(int32_t) const)) == ETypeRegistrationResult::Registered);
    }

    // A signature-carrying overload descriptor can be re-emitted unambiguously, even when
    // two reflected functions share one source identifier.
    {
        FUNCTION_CHECK(RREFLECT_TYPE_WITH_MEMBERS(
            FEmitOverloadSample,
            "Tests_Tests",
            ETypeKind::Struct,
            RREFLECT_FUNCTION_OVERLOAD_OF(FEmitOverloadSample, Scale, "ScaleInt", int32_t (FEmitOverloadSample::*)(int32_t) const),
            RREFLECT_FUNCTION_OVERLOAD_OF(FEmitOverloadSample, Scale, "ScaleFloat", float (FEmitOverloadSample::*)(float) const)) == ETypeRegistrationResult::Registered);

        const FString Emitted = ReflectionCodegen::EmitRegistration(*Registry.FindType<FEmitOverloadSample>());
        FUNCTION_CHECK(Emitted.Contains(
            "    RREFLECT_FUNCTION_OVERLOAD_OF(FEmitOverloadSample, Scale, \"ScaleInt\", "
            "int32_t (FEmitOverloadSample::*)(int32_t) const),\n"));
        FUNCTION_CHECK(Emitted.Contains(
            "    RREFLECT_FUNCTION_OVERLOAD_OF(FEmitOverloadSample, Scale, \"ScaleFloat\", "
            "float (FEmitOverloadSample::*)(float) const)\n);"));
    }

    {
        // Overloads share one source identifier, which a descriptor cannot disambiguate: refused.
        FUNCTION_CHECK(RegisterReflectedType<FEmitOverloaded>(
            "Tests_Tests",
            ETypeKind::Struct,
            "FEmitOverloaded",
            MakeFunction<FEmitOverloaded, static_cast<int32_t (FEmitOverloaded::*)(int32_t) const>(&FEmitOverloaded::Scale)>(
                "ScaleInt", "FEmitOverloaded", "Scale"),
            MakeFunction<FEmitOverloaded, static_cast<float (FEmitOverloaded::*)(float) const>(&FEmitOverloaded::Scale)>(
                "ScaleFloat", "FEmitOverloaded", "Scale")) == ETypeRegistrationResult::Registered);
        FUNCTION_CHECK(ReflectionCodegen::EmitRegistration(*Registry.FindType<FEmitOverloaded>()).IsEmpty());

        // Inspection still describes them, one line each.
        const FString Described = ReflectionInspection::Describe(*Registry.FindType<FEmitOverloaded>());
        FUNCTION_CHECK(Described.Contains("function ScaleInt(int) const -> int invokable true"));
        FUNCTION_CHECK(Described.Contains("function ScaleFloat(float) const -> float invokable true"));
    }

    {
        // A function built by hand carries no source tokens: refused, like a property without any.
        FUNCTION_CHECK(RegisterReflectedType<FDupNames>(
            "Tests_Tests",
            ETypeKind::Struct,
            "FDupNames",
            MakeFunction<FDupNames, &FDupNames::First>("First", "", "")) == ETypeRegistrationResult::Registered);
        FUNCTION_CHECK(ReflectionCodegen::EmitRegistration(*Registry.FindType<FDupNames>()).IsEmpty());
    }

    {
        // Names are author-supplied text. A module name with a newline, a comment terminator
        // and a backslash must not break the generated literal or let the generated comment
        // continue onto another line.
        FTypeInfo ControlCharacters;
        ControlCharacters.Name = "FControlCharacterEmit";
        ControlCharacters.SourceTypeName = "FControlCharacterEmit";
        ControlCharacters.OwningModule = FString("Bad\nModule*/End\\");
        ControlCharacters.Kind = ETypeKind::Struct;
        ControlCharacters.Size = 1;
        ControlCharacters.Alignment = 1;
        FUNCTION_CHECK(Registry.RegisterType(ControlCharacters) == ETypeRegistrationResult::Registered);

        const FString Emitted = ReflectionCodegen::EmitRegistration(
            *Registry.FindType(FString("FControlCharacterEmit")));

        // The literal keeps the newline and the backslash escaped.
        FUNCTION_CHECK(Emitted.Contains("\"Bad\\nModule*/End\\\\\""));
        // The comment has no raw newline or trailing backslash, and its terminator is broken.
        FUNCTION_CHECK(Emitted.Contains(
            "// Reflection registration for 'FControlCharacterEmit' (module 'Bad Module* /End ').\n"));

        FUNCTION_CHECK(Registry.UnregisterType(
            FString("FControlCharacterEmit"),
            FString("Bad\nModule*/End\\")));

        FTypeInfo EscapedControls;
        EscapedControls.Name = "FEscapedControlEmit";
        EscapedControls.SourceTypeName = "FEscapedControlEmit";
        EscapedControls.OwningModule = FString("Control\b\f\vA");
        EscapedControls.Kind = ETypeKind::Struct;
        EscapedControls.Size = 1;
        EscapedControls.Alignment = 1;
        FUNCTION_CHECK(Registry.RegisterType(EscapedControls) == ETypeRegistrationResult::Registered);
        const FString EscapedText = ReflectionCodegen::EmitRegistration(
            *Registry.FindType(FString("FEscapedControlEmit")));
        FUNCTION_CHECK(EscapedText.Contains("\\010\\014\\013A"));
        FUNCTION_CHECK(Registry.UnregisterType(
            FString("FEscapedControlEmit"), FString("Control\b\f\vA")));
    }

    FUNCTION_CHECK(Registry.UnregisterType<FEmitSample>("Tests_Tests"));
    FUNCTION_CHECK(Registry.UnregisterType<FEmitReference>("Tests_Tests"));
    FUNCTION_CHECK(Registry.UnregisterType<FEmitOverloadSample>("Tests_Tests"));
    FUNCTION_CHECK(Registry.UnregisterType<FEmitThisClassOverload>("Tests_Tests"));
    FUNCTION_CHECK(Registry.UnregisterType<FEmitGeneratedOverloadCompile>("Tests_Tests"));
    FUNCTION_CHECK(Registry.UnregisterType<FEmitOverloaded>("Tests_Tests"));
    FUNCTION_CHECK(Registry.UnregisterType<FDupNames>("Tests_Tests"));

    // ---- A type a function signature names cannot leave first -------------------
    FUNCTION_CHECK(!Registry.UnregisterType<FPayload>("Tests_Tests"));
    FUNCTION_CHECK(Registry.FindType<FPayload>() != nullptr);
    FUNCTION_CHECK(Registry.UnregisterType<FFnPlayer>("Tests_Tests"));
    FUNCTION_CHECK(Registry.UnregisterType<FPayload>("Tests_Tests"));
    FUNCTION_CHECK(Registry.GetRegisteredTypeCount() == InitialTypeCount);

    // ---- RObject classes: functions reach the class through RegisterClass<T>() --
    FObjectRegistry& Objects = FObjectRegistry::Get();

    const FClassInfo* ObjectClass = Objects.FindClass(FTestFunctionObject::StaticClassName());
    FUNCTION_CHECK(ObjectClass != nullptr);
    FUNCTION_CHECK(ObjectClass->GetTypeInfo() == Registry.FindType<FTestFunctionObject>());
    FUNCTION_CHECK(ObjectClass->GetFunctions().Num() == 4);
    FUNCTION_CHECK(ObjectClass->FindFunction("ApplyDamage") != nullptr);
    FUNCTION_CHECK(ObjectClass->FindFunction("GetHealth") != nullptr);
    FUNCTION_CHECK(ObjectClass->FindFunction("ScaleInt") != nullptr);
    FUNCTION_CHECK(ObjectClass->FindFunction("ScaleFloat") != nullptr);
    FUNCTION_CHECK(ObjectClass->FindFunction("Scale") == nullptr);   // overloads use their display names
    FUNCTION_CHECK(ObjectClass->FindFunction("ScaleInt")->Parameters[0].TypeName == QualifiedTypeName<int32_t>());
    FUNCTION_CHECK(ObjectClass->FindFunction("ScaleFloat")->Parameters[0].TypeName == QualifiedTypeName<float>());

    const FClassInfo* ChildClass = Objects.FindClass(FTestFunctionChild::StaticClassName());
    FUNCTION_CHECK(ChildClass != nullptr);
    FUNCTION_CHECK(ChildClass->GetFunctions().Num() == 1);                       // only what it declares
    FUNCTION_CHECK(ChildClass->FindFunction("GetArmor") != nullptr);
    FUNCTION_CHECK(ChildClass->GetTypeInfo()->FindFunction("ApplyDamage") == nullptr);   // not copied down
    FUNCTION_CHECK(ChildClass->FindFunction("ApplyDamage") == ObjectClass->FindFunction("ApplyDamage"));   // found via the chain

    {
        FTestFunctionChild* Child = NewObject<FTestFunctionChild>();
        FUNCTION_CHECK(Child != nullptr);

        // The module-pinned invocation path validates the actual registered object and
        // rejects an unrelated RObject before the generated thunk performs its cast.
        RObject* WrongInstance = NewObject<RObject>();
        FUNCTION_CHECK(WrongInstance != nullptr);
        int32_t WrongScaleInput = 3;
        FArgumentList WrongScaleArguments;
        WrongScaleArguments.Add(MakeArgument(WrongScaleInput));
        FReturnValue WrongScaleReturn;
        FUNCTION_CHECK(!ChildClass->FindFunction("ScaleInt")->Call(
            Registry.FindTypeHandle<FTestFunctionObject>(),
            WrongInstance,
            WrongScaleArguments,
            WrongScaleReturn));
        Destroy(WrongInstance);

        // The inherited function was registered on the base type, so the instance is the
        // address of that base.
        FTestFunctionObject* AsBase = Child;

        float Amount = 25.0f;
        FArgumentList DamageArguments;
        DamageArguments.Add(MakeArgument(Amount));
        FUNCTION_CHECK(ChildClass->FindFunction("ApplyDamage")->Call(Registry.FindTypeHandle<FTestFunctionObject>(), AsBase, DamageArguments, NoReturn));
        FUNCTION_CHECK(Child->Health == 75.0f);

        int32_t IntValue = 4;
        int32_t IntResult = 0;
        FArgumentList IntArguments;
        IntArguments.Add(MakeArgument(IntValue));
        FReturnValue IntReturn;
        IntReturn.Data = &IntResult;
        FUNCTION_CHECK(ChildClass->FindFunction("ScaleInt")->Call(Registry.FindTypeHandle<FTestFunctionObject>(), AsBase, IntArguments, IntReturn));
        FUNCTION_CHECK(IntResult == 8);

        // Release the constructed int result through its reflected return type before reuse.
        FUNCTION_CHECK(ChildClass->FindFunction("ScaleInt")->DestroyReturnValue(IntReturn));

        // The RAII result owns its storage and pins the reflected return type's module
        // until the returned value is destroyed.
        FReflectedReturnValue SafeIntReturn;
        FUNCTION_CHECK(!SafeIntReturn.Invoke(
            Registry.FindTypeHandle<FTestFunctionChild>(),
            *ChildClass->FindFunction("ScaleInt"), AsBase, IntArguments));
        FUNCTION_CHECK(SafeIntReturn.Invoke(
            Registry.FindTypeHandle<FTestFunctionObject>(),
            *ChildClass->FindFunction("ScaleInt"), AsBase, IntArguments));
        FUNCTION_CHECK(SafeIntReturn.Get<int32_t>() == 8);
        bool bRejectedWrongReturnType = false;
        try { (void)SafeIntReturn.Get<float>(); }
        catch (const std::bad_cast&) { bRejectedWrongReturnType = true; }
        FUNCTION_CHECK(bRejectedWrongReturnType);

        bool bRejectedPointerAccessToValue = false;
        try { (void)SafeIntReturn.GetPointer<int32_t>(); }
        catch (const std::bad_cast&) { bRejectedPointerAccessToValue = true; }
        FUNCTION_CHECK(bRejectedPointerAccessToValue);
        SafeIntReturn.Reset();

        float FloatValue = 2.0f;
        float FloatResult = 0.0f;
        FArgumentList FloatArguments;
        FloatArguments.Add(MakeArgument(FloatValue));
        FReturnValue FloatReturn;
        FloatReturn.Data = &FloatResult;
        FUNCTION_CHECK(ChildClass->FindFunction("ScaleFloat")->Call(Registry.FindTypeHandle<FTestFunctionObject>(), AsBase, FloatArguments, FloatReturn));
        FUNCTION_CHECK(FloatResult == 6.0f);
        FUNCTION_CHECK(ChildClass->FindFunction("ScaleFloat")->DestroyReturnValue(FloatReturn));

        int32_t Armor = 0;
        FReturnValue ArmorReturn;
        ArmorReturn.Data = &Armor;
        FUNCTION_CHECK(ChildClass->FindFunction("GetArmor")->Call(Registry.FindTypeHandle<FTestFunctionChild>(), Child, NoArguments, ArmorReturn));
        FUNCTION_CHECK(Armor == 5);
        FUNCTION_CHECK(ChildClass->FindFunction("GetArmor")->DestroyReturnValue(ArmorReturn));

        // A scale call with the other overload's argument type is refused.
        FUNCTION_CHECK(!ChildClass->FindFunction("ScaleInt")->Call(Registry.FindTypeHandle<FTestFunctionObject>(), AsBase, FloatArguments, IntReturn));

        Destroy(Child);
    }

    // ---- A class in a shared header registered by more than one module ----------
    //
    // FunctionReflectionShared.h is included by two translation units of this module and by
    // Tests_InterfaceLifetimeTest, which the suite loads and unloads twice. The class is owned
    // by the first module; every later registration used its own TClassReflection list and had
    // to agree with the metadata below. The interface-lifetime checks prove the duplicate was
    // accepted during those loads; this block proves the surviving descriptor is the expected
    // one and that repeated loads did not duplicate or reorder the functions.
    {
        const FTypeInfo* SharedType = Registry.FindType<FSharedFunctionObject>();
        FUNCTION_CHECK(SharedType != nullptr);
        FUNCTION_CHECK(SharedType->OwningModule == "Tests_Tests");
        FUNCTION_CHECK(SharedType->Functions.Num() == 4);
        FUNCTION_CHECK(SharedType->Functions[0].Name == "Add");
        FUNCTION_CHECK(SharedType->Functions[1].Name == "Reset");
        FUNCTION_CHECK(SharedType->Functions[2].Name == "Touch");
        FUNCTION_CHECK(SharedType->Functions[3].Name == "GetValue");
        FUNCTION_CHECK(SharedType->Functions[0].Parameters.Num() == 2);
        FUNCTION_CHECK(SharedType->Functions[0].ReturnTypeName == QualifiedTypeName<int32_t>());
        FUNCTION_CHECK(SharedType->Functions[1].bReturnsVoid);
        FUNCTION_CHECK(SharedType->Functions[3].bIsConst);

        const FClassInfo* SharedClass = Objects.FindClass(FSharedFunctionObject::StaticClassName());
        FUNCTION_CHECK(SharedClass != nullptr);
        FUNCTION_CHECK(SharedClass->GetTypeInfo() == SharedType);
        FUNCTION_CHECK(SharedClass->GetFunctions().Num() == 4);
    }
}

#undef FUNCTION_CHECK
#undef FUNCTION_STRINGIFY
#undef FUNCTION_STRINGIFY_IMPL
