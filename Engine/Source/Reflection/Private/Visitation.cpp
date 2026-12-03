#include "Visitation.h"
#include "Logging/Log.h"

namespace ReflectionVisitation
{
    Reflection_API int32_t VisitEngineReferences(const FTypeInfo& Type, void* Value, FEngineReferenceVisitor Visitor)
    {
        int32_t Visited = 0;
        if (!Value)
        {
            return 0;
        }

        for (const FPropertyInfo& Property : Type.Properties)
        {
            if (Property.Reference == EPropertyReference::EngineObject)
            {
                // The property carries the accessor that reads the member through its real
                // type; nothing here assumes the pointer sits at the start of the storage.
                // A descriptor that reached the registry always has both, but a locally built
                // one may not, so treat a missing accessor as a property that is not a
                // reference rather than calling through null.
                if (!Property.ResolveReference)
                {
                    continue;
                }

                RObject* Object = static_cast<RObject*>(Property.ResolveReference(Value));
                if (Visitor)
                {
                    Visitor(Object, Property);
                }
                ++Visited;
                continue;
            }

            if (Property.Array.IsArray())
            {
                if (!Property.Array.ElementType || !Property.Array.Num || !Property.Array.GetConst)
                    continue;

                const FTypeInfo& ElementType = *Property.Array.ElementType;
                if (ElementType.Kind != ETypeKind::Struct && ElementType.Kind != ETypeKind::Class)
                    continue;

                const void* ArrayAddress = Property.GetConst(Value);
                if (!ArrayAddress)
                    continue;

                const int32_t ElementCount = Property.Array.Num(ArrayAddress);
                for (int32_t Index = 0; Index < ElementCount; ++Index)
                {
                    const void* Element = Property.Array.GetConst(ArrayAddress, Index);
                    if (Element)
                        Visited += VisitEngineReferences(ElementType, const_cast<void*>(Element), Visitor);
                }
                continue;
            }

            if (Property.Map.IsMap())
            {
                if (!Property.Map.ValueType || !Property.Map.ForEach)
                    continue;
                const FTypeInfo& ValueType = *Property.Map.ValueType;
                if (ValueType.Kind != ETypeKind::Struct && ValueType.Kind != ETypeKind::Class)
                    continue;
                const void* MapAddress = Property.GetConst(Value);
                if (!MapAddress)
                    continue;
                struct FMapVisitContext
                {
                    const FTypeInfo* Type;
                    FEngineReferenceVisitor Visitor;
                    int32_t Count;
                } Context{ &ValueType, Visitor, 0 };
                Property.Map.ForEach(MapAddress,
                    [](const void*, const void* MapValue, void* RawContext)
                    {
                        auto& Visit = *static_cast<FMapVisitContext*>(RawContext);
                        if (MapValue)
                            Visit.Count += VisitEngineReferences(*Visit.Type, const_cast<void*>(MapValue), Visit.Visitor);
                    },
                    &Context);
                Visited += Context.Count;
                continue;
            }

            if (!Property.Type)
                continue;

            const FTypeInfo& MemberType = *Property.Type;

            void* Address = nullptr;
            if (Property.GetMutable)
            {
                Address = Property.GetMutable(Value);
            }
            else
            {
                const void* ConstAddress = Property.GetConst(Value);
                Address = const_cast<void*>(ConstAddress);
            }

            if (MemberType.Kind == ETypeKind::Struct || MemberType.Kind == ETypeKind::Class)
            {
                // Value members compose: descend into the member value with its own metadata,
                // so nested structures are walked depth-first without the caller having to
                // know the shape by hand.
                Visited += VisitEngineReferences(MemberType, Address, Visitor);
            }
        }

        return Visited;
    }
}