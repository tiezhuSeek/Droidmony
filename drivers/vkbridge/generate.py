#!/usr/bin/env python3
"""Generate an arm64-to-arm64 Vulkan subset from the same registry as the C headers.

The two ends compile the exact same field walker. Pointers denote presence,
never addresses in the peer. Optional output chains are restored by the caller.
"""
import pathlib
import re
import sys
import xml.etree.ElementTree as ET

vk = ET.parse(sys.argv[1]).getroot()
out = pathlib.Path(sys.argv[2])
out.mkdir(exist_ok=True, parents=True)

def good(e):
    return 'vulkan' in e.get('api', 'vulkan').split(',')

types = {(e.get('name') or e.findtext('name')): e for e in vk.findall('types/type') if good(e)}
cmds = {e.get('name') or e.findtext('proto/name'): e for e in vk.findall('commands/command') if good(e)}
core = [f for f in vk.findall('feature') if good(f) and f.get('number', '2.0') <= '1.3']

def required(nodes, tag):
    return {c.get('name') for f in nodes for g in f.findall('require') if good(g)
            for c in g.findall(tag) if good(c)}

corecmd = required(core, 'command')
# No surface APIs: the OHOS Vulkan loader already owns the swapchain.
extensions = set("""
KHR_external_memory_fd EXT_external_memory_dma_buf EXT_image_drm_format_modifier
KHR_external_semaphore_fd KHR_external_fence_fd KHR_push_descriptor
KHR_dynamic_rendering_local_read EXT_rasterization_order_attachment_access
ARM_rasterization_order_attachment_access EXT_attachment_feedback_loop_layout
EXT_attachment_feedback_loop_dynamic_state EXT_memory_budget EXT_memory_priority
EXT_custom_border_color EXT_border_color_swizzle EXT_4444_formats
EXT_filter_cubic EXT_image_view_min_lod EXT_index_type_uint8
EXT_robustness2 EXT_extended_dynamic_state3 EXT_vertex_input_dynamic_state
EXT_color_write_enable EXT_depth_clip_enable EXT_depth_clip_control
EXT_line_rasterization EXT_provoking_vertex EXT_primitive_topology_list_restart
EXT_pipeline_creation_cache_control EXT_shader_stencil_export EXT_blend_operation_advanced
KHR_maintenance5 KHR_maintenance6 KHR_map_memory2 EXT_shader_demote_to_helper_invocation
EXT_shader_viewport_index_layer EXT_shader_image_atomic_int64 EXT_post_depth_coverage
EXT_queue_family_foreign EXT_shader_subgroup_ballot EXT_shader_subgroup_vote
EXT_shader_atomic_float EXT_shader_atomic_float2 EXT_texel_buffer_alignment
KHR_shader_subgroup_uniform_control_flow KHR_shader_float_controls2
EXT_image_robustness EXT_pipeline_robustness EXT_tooling_info
EXT_sampler_filter_minmax EXT_non_seamless_cube_map EXT_image_2d_view_of_3d
EXT_transform_feedback EXT_primitives_generated_query KHR_vertex_attribute_divisor
EXT_vertex_attribute_divisor EXT_conditional_rendering EXT_multisampled_render_to_single_sampled
EXT_dynamic_rendering_unused_attachments EXT_load_store_op_none KHR_load_store_op_none
KHR_index_type_uint8 KHR_line_rasterization EXT_astc_decode_mode EXT_depth_clamp_zero_one
KHR_shader_clock KHR_shader_subgroup_rotate KHR_shader_quad_control EXT_conservative_rasterization
KHR_robustness2 EXT_rgba10x6_formats EXT_shader_tile_image KHR_shader_expect_assume
KHR_workgroup_memory_explicit_layout KHR_shader_maximal_reconvergence
EXT_mutable_descriptor_type EXT_vertex_attribute_robustness KHR_maintenance7 KHR_maintenance8
""".split())

def supported(e):
    if e.get('platform') is not None or 'vulkan' not in e.get('supported', '').split(','):
        return False
    promoted = e.get('promotedto', '')
    if promoted.startswith('VK_VERSION_') and promoted <= 'VK_VERSION_1_3':
        return True
    return e.get('name')[3:] in extensions

extras = [e for e in vk.findall('extensions/extension') if supported(e)]
available = corecmd | required(extras, 'command')
skip = {'vkGetDeviceProcAddr', 'vkGetInstanceProcAddr'}
available -= skip
available = {c for c in available if not any(i in c for i in
    ('Surface', 'Present', 'Swapchain', 'DescriptorBufferOffsets2', 'EmbeddedSamplers2', 'CustomResolve'))}

def resolve(n, db=types):
    while n in db and db[n].get('alias'):
        n = db[n].get('alias')
    return n

def typ(e): return resolve(e.findtext('type'))
def name(e): return e.findtext('name')
def decl(e):
    return (''.join(e.itertext()) if e.find('comment') is None else ''.join(e.itertext()).split(e.findtext('comment'))[0]).strip()
def ptr(e):
    return (e.find('type').tail or '').count('*') if e.find('type') is not None else 0
def fields(x):
    return [i for i in types[x].findall('member') if good(i)]
def cat(x):
    return types[x].get('category') if x in types else ''
def handle(x): return cat(x) == 'handle'
def dispatch(x): return handle(x) and types[x].findtext('type') == 'VK_DEFINE_HANDLE'
def params(cmd): return [p for p in cmds[cmd].findall('param') if good(p)]
def rettype(cmd): return cmds[cmd].findtext('proto/type')
def rootcmds(): return sorted(set(resolve(c, cmds) for c in available))
def canonical(c): return resolve(c, cmds)
def cls(c): return 'A' + c[2:]
def opname(c): return 'OP_' + c[2:]
def cmdkind(c):
    pp = params(c)
    return typ(pp[0]) if pp else ''

active = set()
def mark(t):
    if t in active or cat(t) not in ('struct', 'handle'):
        return
    active.add(t)
    for m in fields(t):
        mark(typ(m))

for c in rootcmds():
    for p in params(c):
        mark(typ(p))
for t in required(core + extras, 'type'):
    base = resolve(t)
    if cat(base) == 'struct' and types[base].get('structextends') and not base.startswith('VkLoader'):
        mark(base)
active.discard('VkAllocationCallbacks')
structs = sorted(t for t in active if cat(t) == 'struct')
handles = sorted(t for t in active if handle(t))

def code(fname, lines):
    (out / fname).write_text('// Vulkan registry output. See drivers/vkbridge/generate.py.\n' + '\n'.join(lines) + '\n')

def handle_id(t): return 'K_' + t[2:]
def yes(x): return 'true' if x else 'false'
def string_arg(s): return '"' + s + '"'
def is_output(p):
    return ptr(p) > 0 and 'const' not in decl(p) and typ(p) != 'VkAllocationCallbacks'

def countof(e, siblings):
    l = (e.get('altlen') or e.get('len') or '1').split(',')[0]
    if l.isnumeric():
        return l
    if l == 'null-terminated':
        return '1'
    variable = re.search(r'[a-zA-Z_]\w*', l)[0]
    m = next(z for z in siblings if name(z) == variable)
    q = 'a.' + variable
    if ptr(m) and '->' not in l:
        q = '(' + q + '?*' + q + ':0)'
    if '->' in l:
        return '(a.' + variable + '?a.' + l + ':0)'
    return l.replace(variable, q, 1)

def skippable(t):
    if handle(t):
        return False
    if cat(t) != 'struct':
        return True
    return not any(ptr(e) or not skippable(typ(e)) for e in fields(t))

def structure_type(t):
    return next((e.get('values') for e in fields(t) if name(e) == 'sType'), None)

def visitor(owner, e, siblings, command):
    t = typ(e)
    n = name(e)
    q = 'a.' + n
    field = '(void*)&' + q
    output = yes(is_output(e)) if command else 'output'
    if n == 'pNext':
        return [f'next(w,{field},output);']
    if t == 'VkAllocationCallbacks' or cat(t) == 'funcpointer':
        return [f'{q}=nullptr;']
    if t == 'int' and n == 'fd':
        return [f'w.inFd({q},{yes(not command)});']
    if t == 'int' and n == 'pFd':
        return [f'w.outFd({field});']
    if t == 'void' and (n == 'ppData' or ('Template' in owner and n == 'pData')):
        return [f'{q}=nullptr;']
    if not ptr(e) and '[' not in decl(e):
        if handle(t):
            return [f'w.handle({q},{handle_id(t)},{yes(dispatch(t))});']
        if not skippable(t):
            return [f'walk(w,{q},{output});']
        return []
    if not ptr(e):
        if not command:
            if t == 'VkPhysicalDevice':
                return ['if(output) w.group(a.physicalDeviceCount,a.physicalDevices);']
            if not skippable(t):
                raise ValueError((owner, n, t))
            return []
        count = re.search(r'\[(\d+)\]', decl(e))[1]
    else:
        count = countof(e, siblings)
    if t == 'char' and ptr(e) == 1:
        return [f'w.string({field});']
    if t == 'void':
        return [f'w.block({field},{count},1,{output});']
    if t == 'char' and ptr(e) == 2:
        return [f'if(auto v=static_cast<const char**>(w.block({field},{count},sizeof(char*),false)))',
                f'    for(size_t j=0;j<({count})&&w.ok;j++)w.string(&v[j]);']
    if ptr(e) > 1:
        raise ValueError((owner, n, t))
    cond = None
    if owner == 'VkWriteDescriptorSet':
        cond = dict(pImageInfo='imageDesc(a.descriptorType)', pBufferInfo='bufferDesc(a.descriptorType)',
                    pTexelBufferView='texelDesc(a.descriptorType)').get(n)
    if owner == 'VkDescriptorSetLayoutBinding' and n == 'pImmutableSamplers':
        cond = 'a.descriptorType==VK_DESCRIPTOR_TYPE_SAMPLER || a.descriptorType==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER'
    if owner == 'VkFramebufferCreateInfo' and n == 'pAttachments':
        cond = '!(a.flags&VK_FRAMEBUFFER_CREATE_IMAGELESS_BIT)'
    if owner == 'VkSubpassDescription' and n == 'pResolveAttachments':
        cond = 'a.colorAttachmentCount!=0'
    result = []
    if cond:
        result.append(f'if(!({cond})) {q}=nullptr;')
    op = f'w.block({field},{count},sizeof({t}),{output})'
    if skippable(t):
        result.append(op + ';')
        return result
    result += [f'if(auto v=static_cast<{t}*>({op})){{']
    if handle(t) and output == 'true':
        result.append(f'    w.returnHandles(v,{count},{handle_id(t)},{yes(dispatch(t))});')
    else:
        if handle(t):
            do = f'w.handle(v[j],{handle_id(t)},{yes(dispatch(t))});'
        elif owner == 'VkWriteDescriptorSet' and t == 'VkDescriptorImageInfo':
            do = 'imageInfo(w,v[j],a.descriptorType);'
        else:
            do = f'walk(w,v[j],{output});'
        result.append(f'    for(size_t j=0;j<({count})&&w.ok;j++) {do}')
    result.append('}')
    return result

def formals(c, fields_only=False):
    result = []
    for p in params(c):
        s = decl(p)
        if fields_only and not ptr(p) and '[' in s:
            s = 'const ' + typ(p) + ' *' + name(p)
        result.append(s)
    return result

def enums():
    yield 'enum Kind : uint16_t { K_Unknown, ' + ', '.join(map(handle_id, handles)) + ' };'
    yield 'enum Op : uint16_t { OP_Invalid, ' + ', '.join(map(opname, rootcmds())) + ', OP_Count };'
    yield 'static const char*const opNames[]={"Invalid",' + ','.join(map(string_arg, rootcmds())) + '};'
    for c in rootcmds():
        yield 'struct ' + cls(c) + ' { ' + '; '.join(formals(c, True)) + '; };'

def walks():
    for t in structs:
        if not skippable(t):
            yield 'static void walk(Wire&, ' + t + '&,bool);'
    yield 'static void next(Wire&,void*,bool);'
    for t in structs + rootcmds():
        cm = t in cmds
        if not cm and skippable(t):
            continue
        fields_here = params(t) if cm else fields(t)
        yield 'static void walk(Wire&w, ' + (cls(t) if cm else t) + '&a,bool output){'
        for p in fields_here:
            for s in visitor(t, p, fields_here, cm):
                yield '    ' + s
        yield '}'
    yield 'static void next(Wire&w,void*slot,bool output){'
    yield '    if(!w.more(slot))return;'
    yield '    if(++w.depth>48){w.ok=false;return;}'
    yield '    for(unsigned i=0;i<64;i++){'
    yield '        switch((int)w.peek(slot)){'
    seen = set()
    for t in structs:
        s = structure_type(t)
        if not s or not types[t].get('structextends') or s in seen:
            continue
        seen.add(s)
        yield f'        case {s}: if(auto v=static_cast<{t}*>(w.block(slot,1,sizeof({t}),output))) walk(w,*v,output); --w.depth;return;'
    yield '        default: if(w.skip(slot))continue; --w.depth;return;'
    yield '        }'
    yield '    }'
    yield '    w.ok=false;'
    yield '}'

def suffix(c):
    aliases = [a for a in sorted(available) if canonical(a) == c and a != c]
    return (aliases + [None])[0]

local_templates = {c for c in rootcmds() if 'DescriptorUpdateTemplate' in c or
                   'DescriptorSetWithTemplate' in c}

def client():
    for c in rootcmds():
        t = rettype(c)
        if c in local_templates:
            continue
        op = opname(c)
        batch = c.startswith('vkCmd') and t == 'void'
        yield f'static VKAPI_ATTR {t} VKAPI_CALL front_{c}(' + ', '.join(formals(c)) + '){'
        yield f'    {cls(c)} a{{' + ', '.join(name(p) for p in params(c)) + '};'
        if c in ('vkMapMemory2', 'vkMapMemory'):
            b = 'pMemoryMapInfo->' if c == 'vkMapMemory2' else ''
            yield f'    return mapShared({b}memory,{b}offset,{b}size,ppData,[&](){{return (VkResult)sendCall({op},a,false);}});'
        else:
            if c in ('vkUnmapMemory', 'vkFreeMemory', 'vkUnmapMemory2'):
                mem = 'pMemoryUnmapInfo->memory' if c == 'vkUnmapMemory2' else 'memory'
                yield '    unmapShared(' + mem + ');'
            if t == 'void':
                yield f'    sendCall({op},a,{yes(batch)});'
            else:
                yield f'    return ({t})sendCall({op},a,{yes(batch)});'
        yield '}'
    yield '#include "templates.h"'
    yield 'static const Entry procList[]={'
    for c in sorted(available):
        t = canonical(c)
        kind = cmdkind(t)
        level = (0 if t.startswith('vkEnumerateInstance') or t == 'vkCreateInstance' else
                 1 if kind in ('VkInstance', 'VkPhysicalDevice') else 2)
        yield f'    {{"{c}",(PFN_vkVoidFunction)front_{t},{level}}},'
    yield '};'

def host():
    yield 'static bool extension(const char*name,bool device){'
    yield '    static const char* devs[]={' + ','.join(string_arg(e.get('name')) for e in extras if e.get('type') == 'device') + '};'
    yield '    static const char* inst[]={' + ','.join(string_arg(e.get('name')) for e in extras if e.get('type') == 'instance') + '};'
    yield '    if(device){for(auto s:devs)if(!strcmp(s,name))return true;}'
    yield '    else {for(auto s:inst)if(!strcmp(s,name))return true;}return false;'
    yield '}'
    yield 'static int64_t execute(Wire&w,unsigned op){'
    yield '    switch(op){'
    for c in rootcmds():
        if c in local_templates:
            continue
        t = rettype(c)
        args = params(c)
        alias = suffix(c)
        alt = string_arg(alias) if alias else 'nullptr'
        yield f'    case {opname(c)}:{{'
        yield f'        auto p=static_cast<{cls(c)}*>(w.take(sizeof({cls(c)})));if(!p)return failed;'
        yield '        auto&a=*p;'
        if c.startswith('vkDestroy') or c == 'vkFreeMemory':
            for i, y in enumerate(args):
                if handle(typ(y)) and (i or c in ['vkDestroyInstance', 'vkDestroyDevice']):
                    if not ptr(y):
                        yield f'        w.removeLater((uint64_t)a.{name(y)});'
        yield '        if(!decode(w,a))return failed;'
        yield f'        auto fn=(PFN_{c})w.function("{c}",{alt});'
        yield '        int64_t r=0;'
        if c == 'vkEnumerateInstanceVersion':
            yield '        if(a.pApiVersion)*a.pApiVersion=VK_API_VERSION_1_3;'
        elif c in ('vkEnumerateInstanceLayerProperties', 'vkEnumerateDeviceLayerProperties'):
            yield '        if(a.pPropertyCount)*a.pPropertyCount=0;'
        elif c == 'vkEnumerateInstanceExtensionProperties':
            yield '        r=w.extensions(VK_NULL_HANDLE,a.pLayerName,a.pPropertyCount,a.pProperties);'
        elif c == 'vkEnumerateDeviceExtensionProperties':
            yield '        r=w.extensions(a.physicalDevice,a.pLayerName,a.pPropertyCount,a.pProperties);'
        elif c == 'vkMapMemory':
            yield '        r=w.map(a.device,a.memory,a.offset,a.size,a.flags);'
        elif c == 'vkMapMemory2':
            yield '        r=w.map(a.device,a.pMemoryMapInfo->memory,a.pMemoryMapInfo->offset,a.pMemoryMapInfo->size,0);'
        else:
            yield '        if(!fn)return w.missing(op);'
            yield '        before(w,a);if(!w.ok)return failed;'
            call = 'fn(' + ','.join('a.' + name(p) for p in args) + ')'
            yield '        ' + ('' if t == 'void' else 'r=(int64_t)') + call + ';'
            yield '        after(w,a,r);'
        yield '        w.finish(r);return r;'
        yield '    }'
    yield '    default:w.ok=false;return failed;}'
    yield '}'

for path, task in [('args.inc', enums), ('walk.inc', walks), ('client.inc', client), ('host.inc', host)]:
    code(path, task())
print(f'{len(available)} Vulkan entry points, {len(structs)} structures')
