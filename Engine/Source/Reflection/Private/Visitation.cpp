#include "Visitation.h"

namespace ReflectionVisitation
{
    namespace
    {
        int32_t VisitValue(
            const FTypeInfo& Type,
            void* Value,
            FReferenceVisitor Visitor,
            void* Context);

        bool IsComposite(const FTypeInfo* Type)
        {
            return Type && (Type->Kind == ETypeKind::Struct || Type->Kind == ETypeKind::Class);
        }

        int32_t VisitArray(
            const FPropertyInfo& Property,
            const void* Value,
            FReferenceVisitor Visitor,
            void* Context)
        {
            if (!Property.Array.CanSave() || !IsComposite(Property.Array.ElementType) ||
                !Property.GetConst)
            {
                return 0;
            }

            const void* ArrayAddress = Property.GetConst(Value);
            if (!ArrayAddress)
            {
                return 0;
            }

            const int32_t ElementCount = Property.Array.Num(ArrayAddress);
            int32_t Visited = 0;
            for (int32_t Index = 0; Index < ElementCount; ++Index)
            {
                const void* Element = Property.Array.GetConst(ArrayAddress, Index);
                if (Element)
                {
                    Visited += VisitValue(
                        *Property.Array.ElementType,
                        const_cast<void*>(Element),
                        Visitor,
                        Context);
                }
            }
            return Visited;
        }

        struct FMapVisitContext
        {
            const FTypeInfo* KeyType;
            const FTypeInfo* ValueType;
            FReferenceVisitor Visitor;
            void* Context;
            int32_t Count;
        };

        int32_t VisitMap(
            const FPropertyInfo& Property,
            const void* Value,
            FReferenceVisitor Visitor,
            void* Context)
        {
            // ForEach is enough to enumerate; the write-side operations are not needed to
            // traverse. CanSave() checks the read capability without implying load support.
            if (!Property.Map.CanSave() || !Property.GetConst)
            {
                return 0;
            }

            const bool bVisitKeys = IsComposite(Property.Map.KeyType);
            const bool bVisitValues = IsComposite(Property.Map.ValueType);
            if (!bVisitKeys && !bVisitValues)
            {
                return 0;
            }

            const void* MapAddress = Property.GetConst(Value);
            if (!MapAddress)
            {
                return 0;
            }

            FMapVisitContext MapContext{
                Property.Map.KeyType,
                Property.Map.ValueType,
                Visitor,
                Context,
                0
            };

            Property.Map.ForEach(
                MapAddress,
                [](const void* Key, const void* MapValue, void* RawContext)
                {
                    auto& Visit = *static_cast<FMapVisitContext*>(RawContext);
                    if (Key && IsComposite(Visit.KeyType))
                    {
                        Visit.Count += VisitValue(
                            *Visit.KeyType,
                            const_cast<void*>(Key),
                            Visit.Visitor,
                            Visit.Context);
                    }
                    if (MapValue && IsComposite(Visit.ValueType))
                    {
                        Visit.Count += VisitValue(
                            *Visit.ValueType,
                            const_cast<void*>(MapValue),
                            Visit.Visitor,
                            Visit.Context);
                    }
                },
                &MapContext);

            return MapContext.Count;
        }

        int32_t VisitValue(
            const FTypeInfo& Type,
            void* Value,
            FReferenceVisitor Visitor,
            void* Context)
        {
            if (!Value)
            {
                return 0;
            }

            int32_t Visited = 0;
            for (const FPropertyInfo& Property : Type.Properties)
            {
                if (Property.Reference == EPropertyReference::EngineObject)
                {
                    // The property carries the accessor that reads the member through its real
                    // type; nothing here assumes the pointer sits at the start of the storage.
                    // A descriptor that reached the registry always has it, but a locally built
                    // one may not, so treat a missing accessor as a property that is not a
                    // reference rather than calling through null.
                    if (!Property.ResolveReference)
                    {
                        continue;
                    }

                    void* Reference = Property.ResolveReference(Value);
                    if (Visitor)
                    {
                        Visitor(Reference, Property, Context);
                    }
                    ++Visited;
                    continue;
                }

                if (Property.Array.IsArray())
                {
                    Visited += VisitArray(Property, Value, Visitor, Context);
                    continue;
                }

                if (Property.Map.IsMap())
                {
                    Visited += VisitMap(Property, Value, Visitor, Context);
                    continue;
                }

                if (!Property.Type || !Property.GetConst)
                {
                    continue;
                }

                const FTypeInfo& MemberType = *Property.Type;

                void* Address = nullptr;
                if (Property.GetMutable)
                {
                    Address = Property.GetMutable(Value);
                }
                else
                {
                    Address = const_cast<void*>(Property.GetConst(Value));
                }

                if (IsComposite(&MemberType))
                {
                    // Value members compose: descend into the member value with its own metadata,
                    // so nested structures are walked depth-first without the caller having to
                    // know the shape by hand.
                    Visited += VisitValue(MemberType, Address, Visitor, Context);
                }
            }

            return Visited;
        }
    }

    Reflection_API int32_t VisitReferenceProperties(
        const FTypeInfo& Type,
        void* Value,
        FReferenceVisitor Visitor,
        void* Context)
    {
        return VisitValue(Type, Value, Visitor, Context);
    }
}
