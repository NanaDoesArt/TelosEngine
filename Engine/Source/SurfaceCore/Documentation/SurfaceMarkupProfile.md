# Surface XML and CSS profile

Surface content documents use UTF-8 XML files with the `.xml` extension. The public SurfaceCore API accepts this format and translates it inside the selected content backend. Backend markup and backend-specific style syntax are not part of the public contract.

## Document structure

A document has one `<surface>` root, an optional `<head>`, and exactly one `<body>`.

```xml
<surface>
    <head>
        <title>Inventory</title>
        <style src="Inventory.css" />
    </head>
    <body>
        <div id="inventory-panel" class="panel">
            <button id="sort-button" type="button">Sort</button>
            <img src="/Project/Textures/SortIcon" alt="Sort" />
        </div>
    </body>
</surface>
```

The head currently supports one `<title>` and zero or more external `<style src="..."/>` references. Stylesheet paths may be relative to the XML document or rooted at `/Project/`. Parent-directory traversal is rejected.

The body supports these elements:

- Structure and text: `div`, `span`, `p`, `h1`–`h6`, `small`, `strong`, `b`, `em`, `i`, `ul`, `ol`, `li`.
- Interaction: `button`, `a`, `label`, `input`, `textarea`, `select`, `option`.
- Media and separators: `img`, `br`, `hr`.

Global attributes are `id`, `class`, `title`, `style`, `tabindex`, and `role`. `data-*` and `aria-*` attributes are also accepted. Other attributes are element-specific and validated by the frontend. Inline event attributes such as `onclick` are rejected; use the Surface element event-subscription API instead.

XML comments, CDATA sections, the XML declaration, the five predefined XML entities, and numeric character references are supported. Namespaces, document type declarations, processing instructions, unknown elements, duplicate attributes, malformed XML, and unsupported attributes are rejected with a diagnostic.

## CSS profile

External stylesheets use the `.css` extension. The initial profile supports selector lists, element selectors, class and id selectors, descendant/child/adjacent/general-sibling combinators, and these pseudo-classes: `:hover`, `:active`, `:focus`, `:focus-visible`, `:disabled`, `:checked`, `:first-child`, and `:last-child`.

Supported declarations currently include layout and sizing (`display`, `position`, offsets, dimensions, flex properties, alignment, overflow), spacing (`margin`, `padding` and their side-specific forms), borders, backgrounds, color and opacity, typography, cursor and pointer interaction, transforms, transitions, visibility, white-space, and z-index. Each property is checked against the allowlist in `SurfaceMarkupFrontend.cpp`; an unsupported property is a document-load error, not a silently ignored declaration.

At-rules, nested CSS blocks, attribute selectors, pseudo-elements, CSS custom properties, and unsupported properties are not part of this initial profile. The accepted CSS declarations are passed to the private backend after profile validation.

## Deliberate boundaries

The frontend is an XML document profile, not an HTML parser: all elements must be well-formed and explicitly closed or self-closed. It does not execute scripts or support inline event handlers. Interaction is attached through backend-neutral SurfaceCore handles and event subscriptions.

The supported element, attribute, selector, and property sets are intentionally explicit. Expand them as Surface features are implemented and covered by smoke tests rather than silently accepting backend-specific extensions.
