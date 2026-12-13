#pragma once

#include "ReflectionAnnotations.h"

template <typename T>
const char* QualifiedTypeName() { return ""; }

template <typename... TInterfaces>
struct TInterfaceList {};

class FObjectRegistry;
class RObject
{
public:
    virtual ~RObject() = default;
    virtual const char* GetClassName() const { return ""; }
    virtual void* GetReflectionAddress() { return this; }
};

#include "ReflectionFixture.generated.h"

// RCLASS(FakeComment) must not be discovered.
namespace Fixture
{
    RSTRUCT(Config=Game, Transient) struct FVector
    {
        RPROPERTY(Transient)
        float X = 0.0f;
        RPROPERTY()
        float Y = 0.0f;

        RFUNCTION(BlueprintCallable)
        float Length() const { return X + Y; }
    };

    namespace Data
    {
        RSTRUCT() struct FPlayerData
        {
            RPROPERTY()
            int Health = 100;
        };

        // RSTRUCT does not need GENERATED() for public-only types. It is optional when
        // private/protected reflected members need a generated friend access shim.
        RSTRUCT() struct FPrivatePlayerData
        {
            GENERATED()
        private:
            RPROPERTY()
            int Secret = 42;

            RFUNCTION()
            int ReadSecret() const { return Secret; }
        };
    }

    RINTERFACE() class ISensor
    {
        GENERATED()
        virtual float Read() const = 0;
    };

    RINTERFACE() class IAdvancedSensor : public ISensor
    {
        GENERATED()
        virtual int ReadMode() const = 0;
    };

    // The derived name sorts before its base name. Generated registration must
    // still emit the base first, independent of lexical discovery order.
    RCLASS() class FZOrderingBase : public RObject
    {
        GENERATED()
    };

    RCLASS() class FAOrderingDerived : public FZOrderingBase
    {
        GENERATED()
    };

    class FMixin
    {
    public:
        virtual ~FMixin() = default;
    };

    namespace Data
    {
        RINTERFACE() class IInventory
        {
            GENERATED()
            virtual int Count() const = 0;
        };
    }

    RCLASS(Config=Game, Transient) class FRoot : public RObject
    {
        GENERATED()
    private:
        RPROPERTY()
        int PrivateValue = 17;

        RFUNCTION()
        int GetPrivateValue() const { return PrivateValue; }

    public:
        RPROPERTY(Config)
        int Value = 0;

        RFUNCTION(CallInEditor)
        void Reset() { Value = 0; }

        RFUNCTION()
        int Scale(int Value) const { return Value; }

        RFUNCTION()
        float Scale(float Value) const { return Value; }
    };

    RCLASS() class FDevice : public RObject, public FMixin, public ISensor
    {
        GENERATED()
        float Read() const override { return 1.0f; }
    };

    // Comments are whitespace to the preprocessor, so they may separate a
    // reflection macro from the declaration it applies to.
    RSTRUCT() /* comment-separated struct */
    struct FCommentStruct
    {
        RPROPERTY()
        int Value = 0;
    };

    RINTERFACE() /* comment-separated interface */
    class ICommentSensor
    {
        GENERATED()
        virtual int ReadComment() const = 0;
    };

    RCLASS() /* comment-separated base */
    class FCommentBase : public RObject
    {
        GENERATED()
    };

    RCLASS()
    class FCommentDerived : public /* comment before base */ FCommentBase
    {
        GENERATED()
    };

    // Put the outer marker after the nested declaration to verify that each GENERATED()
    // expansion is assigned to its innermost reflected record.
    RCLASS() class FOuterWithNested : public RObject
    {
    public:
        RCLASS() class FNestedObject : public RObject
        {
            GENERATED()
        };

        GENERATED()
    };

    namespace Nested
    {
        RCLASS() class FChild : public FRoot
        {
            GENERATED()
        };
    }

    class FContainer
    {
    public:
        RCLASS() class FNested : public RObject
        {
            GENERATED()
        };
    };
}
