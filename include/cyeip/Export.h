#pragma once

// CyEIP is built as static libraries in v1 (docs/DESIGN.md, section 1.2), so the
// export macro is empty. It marks the public API for a future shared-library build.
#ifndef CYEIP_API
#define CYEIP_API
#endif
