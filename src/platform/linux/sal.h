#pragma once

/// Source Annotations — Linux
///
/// DirectXMath includes the Windows SDK's `sal.h` for its parameter annotations, which mean
/// nothing to Clang.

#define _Analysis_assume_(...)
#define _In_
#define _In_reads_(...)
#define _In_reads_bytes_(...)
#define _Out_
#define _Out_opt_
#define _Out_writes_(...)
#define _Out_writes_bytes_(...)
#define _Success_(...)
#define _Use_decl_annotations_
