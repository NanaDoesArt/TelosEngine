#include "Visitation.h"
#include "Logging/Log.h"

#include <mutex>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ReflectionVisitation
{
    namespace
    {
        struct FVisitContext
        {
            std::vector<std::pair<const FTypeInfo*, const void*>> ActiveValues;
        };

        void WarnUnresolvedTypeOnce(const char* TypeName, const char* Role);
        bool IsComposite(const FTypeInfo* Type);

        int32_t VisitValue(
            const FTypeInfo& Type,
            void* Value,
            FReferenceVisitor Visitor,
            void* Context,
            FVisitContext& VisitState,
            FReferencePropertyFilter Filter,
            void* FilterContext);

        int32_t VisitPropertyValue(
            const FPropertyValueInfo& Info,
            const void* Value,
            const FPropertyInfo& Property,
            FReferenceVisitor Visitor,
            void* Context,
            FVisitContext& VisitState,
            FReferencePropertyFilter Filter,
            void* FilterContext,
            std::size_t Depth);

        struct FNestedMapVisitContext
        {
            const FPropertyValueInfo* KeyInfo = nullptr;
            const FPropertyValueInfo* MappedInfo = nullptr;
            const FPropertyInfo* Property = nullptr;
            FReferenceVisitor Visitor = nullptr;
            void* Context = nullptr;
            FVisitContext* VisitState = nullptr;
            FReferencePropertyFilter Filter = nullptr;
            void* FilterContext = nullptr;
            std::size_t Depth = 0;
            int32_t Count = 0;
        };

        void VisitNestedMapEntry(const void* Key, const void* MappedValue, void* RawContext)
        {
            auto& Visit = *static_cast<FNestedMapVisitContext*>(RawContext);
            if (Key && Visit.KeyInfo)
                Visit.Count += VisitPropertyValue(
                    *Visit.KeyInfo, Key, *Visit.Property, Visit.Visitor, Visit.Context,
                    *Visit.VisitState, Visit.Filter, Visit.FilterContext, Visit.Depth + 1);
            if (MappedValue && Visit.MappedInfo)
                Visit.Count += VisitPropertyValue(
                    *Visit.MappedInfo, MappedValue, *Visit.Property, Visit.Visitor, Visit.Context,
                    *Visit.VisitState, Visit.Filter, Visit.FilterContext, Visit.Depth + 1);
        }

        int32_t VisitPropertyValue(
            const FPropertyValueInfo& Info,
            const void* Value,
            const FPropertyInfo& Property,
            FReferenceVisitor Visitor,
            void* Context,
            FVisitContext& VisitState,
            FReferencePropertyFilter Filter,
            void* FilterContext,
            std::size_t Depth)
        {
            constexpr std::size_t MaxContainerDepth = 256;
            if (!Value)
                return 0;
            if (Depth >= MaxContainerDepth)
            {
                TELOS_LOG(LogCore, Error,
                    "[ReflectionVisitation] Stopped traversal of property '{}': maximum nested-container depth {} exceeded.",
                    Property.Name.CStr(), MaxContainerDepth);
                return 0;
            }

            switch (Info.Kind)
            {
            case EPropertyValueKind::EngineObjectReference:
                if (!Info.ResolveReference)
                    return 0;
                if (Visitor)
                    Visitor(Info.ResolveReference(Value), Property, Context);
                return 1;

            case EPropertyValueKind::Array:
            {
                const FArrayPropertyInfo& Array = Info.Array;
                if (!Array.Num || !Array.GetConst || !Array.ElementValueInfo)
                    return 0;
                const int32_t Count = Array.Num(Value);
                int32_t Visited = 0;
                for (int32_t Index = 0; Index < Count; ++Index)
                {
                    const void* Element = Array.GetConst(Value, Index);
                    if (Element)
                        Visited += VisitPropertyValue(
                            *Array.ElementValueInfo, Element, Property, Visitor, Context,
                            VisitState, Filter, FilterContext, Depth + 1);
                }
                return Visited;
            }

            case EPropertyValueKind::Map:
            {
                const FMapPropertyInfo& Map = Info.Map;
                if (!Map.ForEach || !Map.KeyValueInfo || !Map.MappedValueInfo)
                    return 0;
                FNestedMapVisitContext MapContext{
                    Map.KeyValueInfo, Map.MappedValueInfo, &Property, Visitor, Context,
                    &VisitState, Filter, FilterContext, Depth, 0
                };
                Map.ForEach(Value, &VisitNestedMapEntry, &MapContext);
                return MapContext.Count;
            }

            case EPropertyValueKind::Value:
                if (!Info.Type && Info.TypeName)
                    WarnUnresolvedTypeOnce(Info.TypeName, "nested container value type");
                if (IsComposite(Info.Type))
                    return VisitValue(
                        *Info.Type, const_cast<void*>(Value), Visitor, Context,
                        VisitState, Filter, FilterContext);
                return 0;

            default:
                return 0;
            }
        }

        bool IsComposite(const FTypeInfo* Type)
        {
            return Type && (Type->Kind == ETypeKind::Struct || Type->Kind == ETypeKind::Class);
        }

        // A named but unresolved type may be a legitimate forward reference while
        // modules are still loading. Warn only when visitation actually encounters it,
        // and only once per role/name, so a missing registration is visible without
        // flooding the log every time an object is traversed.
        void WarnUnresolvedTypeOnce(const char* TypeName, const char* Role)
        {
            if (!TypeName || !*TypeName)
            {
                return;
            }

            static std::mutex WarningMutex;
            static std::unordered_set<std::string> WarnedTypes;
            const std::string Key = std::string(Role) + ":" + TypeName;

            bool bShouldLog = false;
            {
                std::lock_guard<std::mutex> Lock(WarningMutex);
                bShouldLog = WarnedTypes.insert(Key).second;
            }

            if (bShouldLog)
            {
                TELOS_LOG(
                    LogCore,
                    Warning,
                    "[ReflectionVisitation] Cannot traverse {} '{}': the reflected type is not registered.",
                    Role,
                    TypeName
                );
            }
        }

        int32_t VisitArray(
            const FPropertyInfo& Property,
            const void* Value,
            FReferenceVisitor Visitor,
            void* Context,
            FVisitContext& VisitState,
            FReferencePropertyFilter Filter,
            void* FilterContext)
        {
            if (!Property.GetConst || !Property.Array.IsArray())
                return 0;

            const void* ArrayAddress = Property.GetConst(Value);
            if (!ArrayAddress)
                return 0;

            const int32_t ElementCount = Property.Array.Num ? Property.Array.Num(ArrayAddress) : 0;
            int32_t Visited = 0;
            if (Property.Array.ElementValueInfo)
            {
                for (int32_t Index = 0; Index < ElementCount; ++Index)
                {
                    const void* Element = Property.Array.GetConst
                        ? Property.Array.GetConst(ArrayAddress, Index) : nullptr;
                    if (Element)
                        Visited += VisitPropertyValue(
                            *Property.Array.ElementValueInfo, Element, Property, Visitor, Context,
                            VisitState, Filter, FilterContext, 0);
                }
                return Visited;
            }

            if (Property.Array.bElementsAreReferences && Property.Array.ResolveReference)
            {
                for (int32_t Index = 0; Index < ElementCount; ++Index)
                {
                    const void* Element = Property.Array.GetConst ? Property.Array.GetConst(ArrayAddress, Index) : nullptr;
                    if (!Element) continue;
                    void* Reference = Property.Array.ResolveReference(Element);
                    if (Visitor) Visitor(Reference, Property, Context);
                    ++Visited;
                }
                return Visited;
            }

            if (!Property.Array.ElementType && Property.Array.ElementTypeName)
                WarnUnresolvedTypeOnce(Property.Array.ElementTypeName, "array element type");
            if (!Property.Array.CanSave() || !IsComposite(Property.Array.ElementType))
                return 0;

            for (int32_t Index = 0; Index < ElementCount; ++Index)
            {
                const void* Element = Property.Array.GetConst(ArrayAddress, Index);
                if (Element)
                {
                    Visited += VisitValue(
                        *Property.Array.ElementType,
                        const_cast<void*>(Element),
                        Visitor,
                        Context,
                        VisitState,
                        Filter,
                        FilterContext);
                }
            }
            return Visited;
        }

        struct FMapVisitContext
        {
            const FTypeInfo* KeyType;
            const FTypeInfo* ValueType;
            bool bKeysAreReferences;
            void* (*ResolveKeyReference)(const void*);
            bool bValuesAreReferences;
            void* (*ResolveValueReference)(const void*);
            const FPropertyInfo* Property;
            FReferenceVisitor Visitor;
            void* Context;
            int32_t Count;
            FVisitContext* VisitState;
            FReferencePropertyFilter Filter;
            void* FilterContext;
        };

        int32_t VisitMap(
            const FPropertyInfo& Property,
            const void* Value,
            FReferenceVisitor Visitor,
            void* Context,
            FVisitContext& VisitState,
            FReferencePropertyFilter Filter,
            void* FilterContext)
        {
            if (Property.Map.KeyValueInfo && Property.Map.MappedValueInfo)
            {
                if (!Property.GetConst || !Property.Map.ForEach)
                    return 0;
                const void* MapAddress = Property.GetConst(Value);
                if (!MapAddress)
                    return 0;
                FNestedMapVisitContext MapContext{
                    Property.Map.KeyValueInfo, Property.Map.MappedValueInfo, &Property,
                    Visitor, Context, &VisitState, Filter, FilterContext, 0, 0
                };
                Property.Map.ForEach(MapAddress, &VisitNestedMapEntry, &MapContext);
                return MapContext.Count;
            }

            // ForEach is enough to enumerate; the write-side operations are not needed to
            // traverse. CanSave() checks the read capability without implying load support.
            if (!Property.Map.bKeysAreReferences && !Property.Map.KeyType && Property.Map.KeyTypeName)
            {
                WarnUnresolvedTypeOnce(Property.Map.KeyTypeName, "map key type");
            }
            if (!Property.Map.bValuesAreReferences && !Property.Map.ValueType && Property.Map.ValueTypeName)
            {
                WarnUnresolvedTypeOnce(Property.Map.ValueTypeName, "map value type");
            }

            if (!Property.Map.CanVisit() || !Property.GetConst)
            {
                return 0;
            }

            const bool bVisitKeys = Property.Map.bKeysAreReferences || IsComposite(Property.Map.KeyType);
            const bool bVisitValues = Property.Map.bValuesAreReferences || IsComposite(Property.Map.ValueType);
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
                Property.Map.bKeysAreReferences,
                Property.Map.ResolveKeyReference,
                Property.Map.bValuesAreReferences,
                Property.Map.ResolveValueReference,
                &Property,
                Visitor,
                Context,
                0,
                &VisitState,
                Filter,
                FilterContext
            };

            Property.Map.ForEach(
                MapAddress,
                [](const void* Key, const void* MapValue, void* RawContext)
                {
                    auto& Visit = *static_cast<FMapVisitContext*>(RawContext);
                    if (Key && Visit.bKeysAreReferences && Visit.ResolveKeyReference)
                    {
                        if (Visit.Visitor) Visit.Visitor(Visit.ResolveKeyReference(Key), *Visit.Property, Visit.Context);
                        ++Visit.Count;
                    }
                    else if (Key && IsComposite(Visit.KeyType))
                    {
                        Visit.Count += VisitValue(
                            *Visit.KeyType, const_cast<void*>(Key), Visit.Visitor, Visit.Context,
                            *Visit.VisitState, Visit.Filter, Visit.FilterContext);
                    }
                    if (MapValue && Visit.bValuesAreReferences && Visit.ResolveValueReference)
                    {
                        if (Visit.Visitor) Visit.Visitor(Visit.ResolveValueReference(MapValue), *Visit.Property, Visit.Context);
                        ++Visit.Count;
                    }
                    else if (MapValue && IsComposite(Visit.ValueType))
                    {
                        Visit.Count += VisitValue(
                            *Visit.ValueType, const_cast<void*>(MapValue), Visit.Visitor, Visit.Context,
                            *Visit.VisitState, Visit.Filter, Visit.FilterContext);
                    }
                },
                &MapContext);

            return MapContext.Count;
        }

        int32_t VisitValue(
            const FTypeInfo& Type,
            void* Value,
            FReferenceVisitor Visitor,
            void* Context,
            FVisitContext& VisitState,
            FReferencePropertyFilter Filter,
            void* FilterContext)
        {
            if (!Value)
            {
                return 0;
            }

            constexpr std::size_t MaxVisitDepth = 256;
            if (VisitState.ActiveValues.size() >= MaxVisitDepth)
            {
                TELOS_LOG(LogCore, Error,
                    "[ReflectionVisitation] Stopped traversal of '{}': maximum composite depth {} exceeded.",
                    Type.Name.CStr(), MaxVisitDepth);
                return 0;
            }

            // Malformed descriptors/accessors can create a recursive value graph. Guard
            // the active (type,address) path so genuine nested values of the same type at
            // different addresses still visit, while a callback returning an ancestor
            // address cannot recurse forever.
            for (const auto& Active : VisitState.ActiveValues)
                if (Active.first == &Type && Active.second == Value)
                    return 0;
            VisitState.ActiveValues.emplace_back(&Type, Value);

            int32_t Visited = 0;
            for (const FPropertyInfo& Property : Type.Properties)
            {
                if (Filter && !Filter(Property, FilterContext))
                    continue;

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
                    Visited += VisitArray(
                        Property, Value, Visitor, Context, VisitState, Filter, FilterContext);
                    continue;
                }

                if (Property.Map.IsMap())
                {
                    Visited += VisitMap(
                        Property, Value, Visitor, Context, VisitState, Filter, FilterContext);
                    continue;
                }

                if (!Property.Type || !Property.GetConst)
                {
                    if (!Property.Type && Property.TypeName)
                    {
                        WarnUnresolvedTypeOnce(Property.TypeName, "property type");
                    }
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
                    Visited += VisitValue(
                        MemberType, Address, Visitor, Context, VisitState, Filter, FilterContext);
                }
            }

            VisitState.ActiveValues.pop_back();
            return Visited;
        }
    }

    Reflection_API int32_t VisitReferenceProperties(
        const FTypeInfoHandle& OwnerType,
        void* Value,
        FReferenceVisitor Visitor,
        void* Context)
    {
        return VisitReferencePropertiesWithFilter(
            OwnerType, Value, Visitor, Context, nullptr, nullptr);
    }

    Reflection_API int32_t VisitReferencePropertiesWithFilter(
        const FTypeInfoHandle& OwnerType,
        void* Value,
        FReferenceVisitor Visitor,
        void* Context,
        FReferencePropertyFilter Filter,
        void* FilterContext)
    {
        if (!OwnerType)
            return 0;
        FVisitContext VisitState;
        return VisitValue(
            *OwnerType, Value, Visitor, Context, VisitState, Filter, FilterContext);
    }
}
