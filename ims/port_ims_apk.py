#!/usr/bin/env python3
"""Port the pinned bullhead APK as data, using the locally built 12L framework."""
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
from collections import Counter
from dataclasses import dataclass, field
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
TREE = HERE.parents[3]
INPUT = TREE.parent / "downloads/bullhead-opm3/ims/ims.apk"
SHA256 = "528f9d913aa5ca70cf8c64265ead893990d43fc41b8b386ffb6e6fbc4670936f"
TOOLS = TREE / "prebuilts/extract-tools/common/smali"
JARS = TREE / "out/target/common/obj/JAVA_LIBRARIES"
BOOT_MODULES = """
framework-minus-apex framework framework-graphics ext telephony-common voip-common ims-common
core-oj core-libart bouncycastle core-icu4j framework-appsearch conscrypt android.net.ipsec.ike
updatable-media framework-mediaprovider framework-statsd framework-permission
framework-permission-s framework-scheduling framework-sdkextensions framework-connectivity
framework-tethering framework-wifi
""".split()
PREFIXES = ("Landroid/", "Lcom/android/", "Lorg/codeaurora/")
TYPE = r"L[\w/$-]+;"
MOVED = {
    "Lcom/android/ims/" + name: "Landroid/telephony/ims/" + name
    for name in ("ImsCallProfile", "ImsReasonInfo", "ImsStreamMediaProfile", "ImsSsInfo",
                 "ImsCallForwardInfo", "ImsSuppServiceNotification", "ImsConferenceState")
}
MOVED["Lcom/android/ims/internal/ImsVideoCallProvider"] = (
    "Landroid/telephony/ims/ImsVideoCallProvider"
)
DESCRIPTOR = re.compile(r"(" + "|".join(map(re.escape, MOVED)) + r")(?=[;$])")
# 12L libcore made the typed System.arraycopy overloads private; the Oreo APK calls the byte[] one
# (IllegalAccessError in ImsSenderRxr.encodeMsg on the first 12L boot, 26.11.2026). The public
# Object overload performs the same copy.
ARRAYCOPY = re.compile(r"Ljava/lang/System;->arraycopy\(\[[ZBCSIJFD]I\[[ZBCSIJFD]II\)V")
ARRAYCOPY_PUBLIC = "Ljava/lang/System;->arraycopy(Ljava/lang/Object;ILjava/lang/Object;II)V"
MEMBER_REF = re.compile(
    rf"^\s+(invoke-[\w/-]+|[is]get[\w/-]*|[is]put[\w/-]*)\s+.*?,\s*"
    rf"(\[ *{TYPE}|{TYPE})->([^\s,]+)", re.M
)
# Names are kept in DEX form, with an explicit field descriptor separator.
MEMBER_DECL = re.compile(r"^\.(method|field) (.*?)(?: = .*|)$", re.M)
JAVAP_CLASS = re.compile(r"^(.*?)\b(class|interface) ([\w.$]+)(.*?) \{$")


@dataclass
class Class:
    flags: set
    parents: list
    members: dict = field(default_factory=dict)


def descriptor(name):
    return "L" + name.replace(".", "/") + ";"


def apk_classes(files):
    classes = {}
    for body in files.values():
        decl = re.search(r"^\.class (.*?) *(L[^;]+;)$", body, re.M)
        parents = re.findall(r"^\.(?:super|implements) (L[^;]+;)$", body, re.M)
        info = Class(set(decl[1].split()), parents)
        for _, declaration in MEMBER_DECL.findall(body):
            *flags, member = declaration.split()
            info.members[member] = set(flags)
        classes[decl[2]] = info
    return classes


def framework_jars():
    jars = []
    for module in BOOT_MODULES:
        locations = [JARS / (module + "_intermediates")]
        locations.extend(sorted(JARS.glob(module + ".com.android.*_intermediates")))
        for location in locations:
            for name in ("classes.jar", "classes-header.jar"):
                jar = location / name
                if jar.is_file():
                    jars.append(jar)
                    break
    for required in ("framework-minus-apex", "telephony-common", "ims-common"):
        if not any(jar.parent.name == required + "_intermediates" for jar in jars):
            raise SystemExit(f"Missing 12L {required} class jar under {JARS}")
    return jars


class Framework:
    def __init__(self, jars):
        self.jars = jars
        self.classes = {}
        self.available = set()
        for jar in jars:
            with ZipFile(jar) as archive:
                self.available.update("L" + name[:-6] + ";" for name in archive.namelist()
                                      if name.endswith(".class"))

    def load(self, descriptors):
        pending = (set(descriptors) & self.available) - self.classes.keys()
        while pending:
            batch = sorted(pending)[:200]
            output = subprocess.check_output(
                ["javap", "-p", "-s", "-classpath", os.pathsep.join(map(str, self.jars)),
                 *(name[1:-1].replace("/", ".") for name in batch)], text=True
            )
            loaded = set()
            for line in output.splitlines():
                if match := JAVAP_CLASS.fullmatch(re.sub(r"<[^<>]*>", "", line)):
                    flags, kind, name, parents = match.groups()
                    extends = " extends " in parents
                    parents = re.findall(r"[\w.$]+", parents)
                    info = Class(set(flags.split()) | {kind}, [
                        descriptor(parent) for parent in parents
                        if parent not in ("extends", "implements")
                    ])
                    class_name = descriptor(name)
                    if kind == "class" and not extends and name != "java.lang.Object":
                        info.parents.insert(0, "Ljava/lang/Object;")
                    self.classes[class_name] = info
                    loaded.add(class_name)
                elif line.startswith("    descriptor: "):
                    signature = line.split()[-1]
                    if declaration == "static {};":
                        continue
                    # javap emits an erased descriptor even for generic declarations.
                    left = declaration.split("(", 1)[0].removesuffix(";").split()
                    member = left[-1]
                    flags = set(left[:-1])
                    if signature.startswith("("):
                        if member == name:
                            member = "<init>"
                    else:
                        member += ":"
                    info.members[member + signature] = flags
                elif line.startswith("  ") and not line.startswith("    "):
                    declaration = line.strip()
            if loaded != set(batch):
                raise RuntimeError(f"Could not parse javap declarations: {set(batch) - loaded}")
            pending.update(parent for name in batch for parent in self.classes[name].parents
                           if parent in self.available)
            pending.difference_update(self.classes)


def ancestry(classes, name):
    seen = set()
    queue = [name]
    for current in queue:
        if current not in seen and current in classes:
            seen.add(current)
            yield current
            queue.extend(classes[current].parents)


def member_name(member):
    return re.split(r"[:(]", member, maxsplit=1)[0]


def references(files):
    for path, body in files.items():
        caller = re.search(r"^\.class .*? *(L[^;]+;)$", body, re.M)[1]
        # Remove comments and quoted literals so log strings cannot create false references.
        code = re.sub(r'"(?:\\.|[^"\\])*"|#[^\n]*', "", body)
        for op, owner, member in MEMBER_REF.findall(code):
            if owner.startswith(PREFIXES):
                yield op, owner, member, caller, path
        for owner in set(re.findall(TYPE, code)):
            if owner.startswith(PREFIXES):
                yield "type", owner, "", caller, path


def audit(files, framework):
    local = apk_classes(files)
    refs = list(references(files))
    framework.load({owner for _, owner, _, _, _ in refs})
    classes = framework.classes | local
    results = {}
    for op, owner, member, caller, path in refs:
        if owner in local and not member:
            continue
        lineage = ancestry(classes, owner)
        if member_name(member) == "<init>":
            lineage = (owner,) if owner in classes else ()
        found = next((item for item in lineage if member in classes[item].members), None)
        if found in local:
            continue
        detail = ""
        if owner not in classes:
            status = "missing"
        elif not member:
            status = "OK"
        elif found:
            flags = classes[found].members[member]
            same_package = caller.rpartition("/")[0] == found.rpartition("/")[0]
            accessible = ("public" in flags or
                          ("private" not in flags and same_package) or
                          ("protected" in flags and found in ancestry(classes, caller)))
            if op.startswith(("iput", "sput")) and "final" in flags and found != caller:
                accessible = False
            static = op.startswith(("invoke-static", "sget", "sput"))
            status = "OK" if accessible and static == ("static" in flags) else "signature changed"
            if status != "OK":
                detail = "12L access or static modifier changed"
        else:
            candidates = sorted({candidate for item in ancestry(classes, owner)
                                 for candidate in classes[item].members
                                 if member_name(candidate) == member_name(member)})
            status = "signature changed" if candidates else "missing"
            detail = ", ".join(candidates)
        key = (op, owner, member, status, detail)
        results.setdefault(key, set()).add(path.as_posix())
    return results


SMALI_DIR = Path("org/codeaurora/ims")
LEGACY = "Lcom/android/ims/internal/"
MODERN_LISTENER = "Landroid/telephony/ims/aidl/IImsCallSessionListener;"
LISTENER_WRAPPER = "Landroid/telephony/ims/ImsCallSessionListener;"
LEGACY_LISTENER = LEGACY + "IImsCallSessionListener;"
CALLBACK_ADAPTER = "Lorg/codeaurora/ims/TalkmanCallSessionListener;"
VT_AVAILABLE = "Lcom/android/internal/R$bool;->config_device_vt_available:I"


def patch(files, framework):
    notes = []
    for path, body in files.items():
        files[path], count = DESCRIPTOR.subn(lambda match: MOVED[match[1]], body)
        if count:
            notes.append((path, count))
    arraycopy = 0
    for path, body in files.items():
        files[path], count = ARRAYCOPY.subn(ARRAYCOPY_PUBLIC, body)
        arraycopy += count
    print(f"typed System.arraycopy calls moved to the public overload: {arraycopy}")
    # Oreo's implementations were themselves binders. 12L's identically named
    # implementation bases wrap binders and cannot be returned from vendor AIDL.
    for short, interface in {
        "ImsCallSession": "IImsCallSession",
        "ImsConfig": "IImsConfig",
        "ImsUt": "IImsUt",
        "ImsEcbm": "IImsEcbm",
    }.items():
        path = SMALI_DIR / (short + "Impl.smali")
        files[path] = files[path].replace(
            "Landroid/telephony/ims/stub/" + short + "ImplBase;", LEGACY + interface + "$Stub;"
        )
    for short in ("ImsCallSession", "ImsUt"):
        path = SMALI_DIR / (short + "ListenerProxy.smali")
        files[path] = files[path].replace(
            "Landroid/telephony/ims/stub/" + short + "ListenerImplBase;", "Ljava/lang/Object;"
        )
    config = SMALI_DIR / "ImsConfigImpl.smali"
    files[config] = files[config].replace("const v5, 0x112003b", "sget v5, " + VT_AVAILABLE)
    report_unsupported_config_query(files)
    guard_video_jni(files)
    patch_registration_lifetime(files)
    patch_supp_notification(files)
    adapt_call_listener(files, framework)
    return notes


def report_unsupported_config_query(files):
    # The Oreo implementation only checks permission and never replies.
    # Answer with unknown/failed so the 12L compat adapter can release its latch.
    path = SMALI_DIR / "ImsConfigImpl.smali"
    body = files[path]
    start = body.index(".method public getFeatureValue(")
    end = body.index(".end method", start)
    method = body[start:end].replace(".registers 5", ".registers 6")
    method = method.replace("    return-void", """    if-eqz p3, :query_done
    const/4 v0, -0x1
    const/4 v1, 0x1
    invoke-interface {p3, p1, p2, v0, v1}, Lcom/android/ims/ImsConfigListener;->onGetFeatureResponse(IIII)V

    :query_done
    return-void""")
    files[path] = body[:start] + method + body[end:]


def guard_video_jni(files):
    # 12L libgui lacks the Surface constructor required by the Oreo media JNI.
    # Keep the video path and gate all entry points with Talkman's VT overlay.
    service = SMALI_DIR / "ImsService.smali"
    binder = SMALI_DIR / "ImsService$1.smali"
    session = SMALI_DIR / "ImsCallSessionImpl.smali"
    subscription = SMALI_DIR / "ImsServiceSub.smali"
    service_type = "Lorg/codeaurora/ims/ImsService;"
    check = service_type + "->talkmanDeviceVtAvailable(Landroid/content/Context;)Z"
    files[service] += f"""
.method static talkmanDeviceVtAvailable(Landroid/content/Context;)Z
    .locals 2

    invoke-virtual {{p0}}, Landroid/content/Context;->getResources()Landroid/content/res/Resources;
    move-result-object v0
    sget v1, {VT_AVAILABLE}
    invoke-virtual {{v0, v1}}, Landroid/content/res/Resources;->getBoolean(I)Z
    move-result v0
    return v0
.end method
"""
    init = "    invoke-static {v3, p0}, Lcom/qualcomm/ims/vt/ImsVideoGlobals;->init"
    body = files[service]
    start = body.rfind("    iget-object v3,", 0, body.index(init))
    end = body.index("    .line 98", start)
    files[service] = body[:start] + f"""    invoke-static {{p0}}, {check}
    move-result v3
    if-eqz v3, :skip_vt_init

""" + body[start:end] + "    :skip_vt_init\n" + body[end:]

    body = files[binder]
    start = body.index("    invoke-static {}, Lcom/qualcomm/ims/vt/ImsVideoGlobals;->getInstance")
    end = body.index("    .line 279", start)
    files[binder] = body[:start] + f"""    iget-object v1, p0, Lorg/codeaurora/ims/ImsService$1;->this$0:{service_type}
    invoke-static {{v1}}, {check}
    move-result v1
    if-eqz v1, :skip_vt_sub

""" + body[start:end] + "    :skip_vt_sub\n" + body[end:]

    body = files[session]
    start = body.index("    if-eqz p1, :cond_2e", body.index(".method private maybeCreateVideoProvider"))
    files[session] = body[:start] + f"""    iget-object v0, p0, Lorg/codeaurora/ims/ImsCallSessionImpl;->mContext:Landroid/content/Context;
    invoke-static {{v0}}, {check}
    move-result v0
    if-eqz v0, :cond_2e

""" + body[start:]

    body = files[subscription]
    start = body.index("    const/4 v2, 0x3", body.index(".method public isVTGloballySupported"))
    files[subscription] = body[:start] + f"""    iget-object v0, p0, Lorg/codeaurora/ims/ImsServiceSub;->mContext:Landroid/content/Context;
    invoke-static {{v0}}, {check}
    move-result v0
    if-eqz v0, :cond_f

""" + body[start:]


def patch_registration_lifetime(files):
    # The blob's close only checked permission. Tie the open listener to its
    # service ID so it can be removed cleanly when the compat feature disappears.
    binder = SMALI_DIR / "ImsService$1.smali"
    binder_type = "Lorg/codeaurora/ims/ImsService$1;"
    sub = SMALI_DIR / "ImsServiceSub.smali"
    sub_type = "Lorg/codeaurora/ims/ImsServiceSub;"
    listener = LEGACY + "IImsRegistrationListener;"
    start = files[binder].index(".method public close(I)V")
    end = files[binder].index("    return-void", start)
    files[binder] = files[binder][:end] + f"""    const/4 v0, 0x0
    invoke-virtual {{p0, p1, v0}}, {binder_type}->setRegistrationListener(I{listener})V

""" + files[binder][end:]

    body = files[sub]
    start = body.index(".method public getServiceId(")
    end = body.index(".end method", start)
    opening = body[start:end]
    opening = opening.replace(
        f"    invoke-virtual {{p0, p1, p3}}, {sub_type}->addRegistrationListener(I{listener})V",
        "",
    )
    first = opening.index("    .line 204")
    last = opening.index("    goto :goto_5\n", first)
    tracker = "Lorg/codeaurora/ims/ImsServiceClassTracker;"
    opening = opening[:first] + f"""    :goto_77
    invoke-virtual {{v0}}, {tracker}->getServiceId()I
    move-result v6
    invoke-virtual {{p0, v6, p3}}, {sub_type}->setRegistrationListener(I{listener})V
    if-eqz p3, :goto_5
    invoke-direct {{p0, p3}}, {sub_type}->createFeatureCapabilityCallBackThread({listener})V

""" + opening[last:]
    body = body[:start] + opening + body[end:]

    start = body.index(".method public setRegistrationListener(")
    first = body.index("    invoke-interface {v2, v3, p2}, Ljava/util/Map;->put", start)
    body = body[:first] + """    if-nez p2, :replace_listener
    invoke-interface {v2, v3}, Ljava/util/Map;->remove(Ljava/lang/Object;)Ljava/lang/Object;
    return-void

    :replace_listener
""" + body[first:]
    files[sub] = body


def patch_supp_notification(files):
    path = SMALI_DIR / "ImsServiceClassTracker.smali"
    notification = "Landroid/telephony/ims/ImsSuppServiceNotification;"
    source = "Lorg/codeaurora/ims/ImsQmiIF$SuppSvcNotification;"
    tracker = "Lorg/codeaurora/ims/ImsServiceClassTracker;"
    start = files[path].index(f"    new-instance v3, {notification}")
    end = files[path].index("    :cond_6d", start)
    # The four ints are notification type, code, index, and the original default type (0).
    files[path] = files[path][:start] + f"""    invoke-direct {{p0, p1}}, {tracker}->talkmanSuppNotification({source}){notification}

    move-result-object v3

""" + files[path][end:] + f"""
.method private talkmanSuppNotification({source}){notification}
    .locals 7

    new-instance v0, {notification}
    invoke-virtual {{p1}}, {source}->getIndex()I
    move-result v3
    const/4 v4, 0x0
    invoke-virtual {{p1}}, {source}->getNumber()Ljava/lang/String;
    move-result-object v5
    const/4 v6, 0x0
    invoke-virtual {{p1}}, {source}->getHistoryInfo()Ljava/lang/String;
    move-result-object v1
    if-eqz v1, :build_notification
    invoke-virtual {{v1}}, Ljava/lang/String;->isEmpty()Z
    move-result v2
    if-nez v2, :build_notification
    const-string v2, "\\r\\n"
    invoke-virtual {{v1, v2}}, Ljava/lang/String;->split(Ljava/lang/String;)[Ljava/lang/String;
    move-result-object v6
    invoke-direct {{p0, v6}}, {tracker}->parsePhoneNumbers([Ljava/lang/String;)V

    :build_notification
    invoke-virtual {{p1}}, {source}->getNotificationType()I
    move-result v1
    invoke-virtual {{p1}}, {source}->getCode()I
    move-result v2
    invoke-direct/range {{v0 .. v6}}, {notification}-><init>(IIIILjava/lang/String;[Ljava/lang/String;)V
    return-object v0
.end method
"""


def adapt_call_listener(files, framework):
    # Keep the vendor's callback queue and support the original listener argument
    # to IImsService.createCallSession. 12L installs its newer listener separately.
    framework.load({LEGACY_LISTENER, LISTENER_WRAPPER})
    legacy = framework.classes[LEGACY_LISTENER]
    modern = framework.classes[LISTENER_WRAPPER]
    wrapper_field = CALLBACK_ADAPTER + "->listener:" + LISTENER_WRAPPER
    parent = LEGACY_LISTENER[:-1] + "$Stub;"
    path = SMALI_DIR / "ImsCallSessionImpl.smali"
    session = "Lorg/codeaurora/ims/ImsCallSessionImpl;"
    files[path] += f"""
.method public setListener({MODERN_LISTENER})V
    .locals 1

    const/4 v0, 0x0
    if-eqz p1, :set_listener
    new-instance v0, {CALLBACK_ADAPTER}
    invoke-direct {{v0, p1}}, {CALLBACK_ADAPTER}-><init>({MODERN_LISTENER})V
    :set_listener
    invoke-virtual {{p0, v0}}, {session}->setListener({LEGACY_LISTENER})V
    return-void
.end method
"""
    adapter = f""".class final {CALLBACK_ADAPTER}
.super {parent}

.field private final listener:{LISTENER_WRAPPER}

.method constructor <init>({MODERN_LISTENER})V
    .locals 1

    invoke-direct {{p0}}, {parent}-><init>()V
    new-instance v0, {LISTENER_WRAPPER}
    invoke-direct {{v0, p1}}, {LISTENER_WRAPPER}-><init>({MODERN_LISTENER})V
    iput-object v0, p0, {wrapper_field}
    return-void
.end method
"""
    for member, flags in sorted(legacy.members.items()):
        if "abstract" not in flags:
            continue
        method, args = member.split("(", 1)
        target_name = {"callSessionStarted": "callSessionInitiated",
                       "callSessionStartFailed": "callSessionInitiatedFailed"}.get(method, method)
        for drop_session in (False, True):
            target_args = args
            first_arg = 1
            if drop_session:
                target_args = args.removeprefix(LEGACY + "IImsCallSession;")
                if target_args == args:
                    continue
                first_arg = 2
            target = target_name + "(" + target_args
            if target not in modern.members:
                continue
            types = re.findall(r"\[*" + TYPE + r"|\[*[ZBSCIFJD]", target_args.split(")", 1)[0])
            registers = ["v0"] + [f"p{n}" for n in range(first_arg, first_arg + len(types))]
            adapter += f"""
.method public {member}
    .locals 1

    iget-object v0, p0, {wrapper_field}
    invoke-virtual {{{", ".join(registers)}}}, {LISTENER_WRAPPER}->{target}
    return-void
.end method
"""
            break
    files[SMALI_DIR / "TalkmanCallSessionListener.smali"] = adapter


def complete_stubs(files, framework):
    local = apk_classes(files)
    framework.load({parent for info in local.values() for parent in info.parents})
    classes = framework.classes | local
    added = []
    for path, body in files.items():
        name = re.search(r"^\.class .*? *(L[^;]+;)$", body, re.M)[1]
        if "abstract" in local[name].flags or "interface" in local[name].flags:
            continue
        methods = {}
        for ancestor in ancestry(classes, name):
            for member, flags in classes[ancestor].members.items():
                if "(" in member and not flags.intersection({"static", "private"}):
                    methods.setdefault(member, flags)
        missing = {member for member, flags in methods.items() if "abstract" in flags}
        for member in sorted(missing):
            result = member.split(")", 1)[1]
            if result == "V":
                code = "return-void"
            elif result in ("J", "D"):
                code = "const-wide/16 v0, 0x0\n    return-wide v0"
            elif result.startswith(("L", "[")):
                code = "const/4 v0, 0x0\n    return-object v0"
            else:
                default = "-0x1" if result == "I" else "0x0"
                code = f"const/4 v0, {default}\n    return v0"
            files[path] += f'''
.method public {member}
    .locals 2

    const-string v0, "TalkmanImsPort"
    const-string v1, "Unsupported: {name}->{member}"
    invoke-static {{v0, v1}}, Landroid/util/Log;->w(Ljava/lang/String;Ljava/lang/String;)I
    {code}
.end method
'''
            added.append((name, member))
    return added


def report_for(baseline, final, rewrites, added, jars, apk):
    counts = Counter(key[3] for key in final)
    failures = {"missing", "signature changed"}
    remaining = {(owner, member) for _, owner, member, status, _ in final if status in failures}
    # A rewritten owner or parameter can still have an unresolved 12L member.
    fixed = [key for key in baseline if key[3] in failures
             and tuple(DESCRIPTOR.sub(lambda m: MOVED[m[1]], part) for part in key[1:3])
             not in remaining]
    gaps = counts["missing"] + counts["signature changed"]
    summary = (f'{counts["OK"]} OK, {len(fixed)} fixed, {gaps} gaps '
               f'({counts["missing"]} missing, {counts["signature changed"]} signature changed), '
               f'{len(added)} generated overrides.')
    lines = [
        "# Bullhead IMS APK port report", "", summary, "",
        f"- Input SHA-256 `{SHA256}`",
        f"- Unsigned output SHA-256 `{hashlib.sha256(apk.read_bytes()).hexdigest()}`",
        f"- Descriptor substitutions in {len(rewrites)} files "
        f"({sum(count for _, count in rewrites)} occurrences, including debug metadata).",
        "- Counts use distinct opcode/type and target combinations. The audit covers descriptor "
        "types, including superclasses, interfaces, casts and const-class, plus method and field "
        "linkage. It checks static and access modifiers and resolves inherited members.",
        "- Framework reference jars: " + ", ".join(f"`{jar.relative_to(JARS)}`" for jar in jars),
        "- Device behavior, reflection, native calls and callback semantics require separate checks.",
        "", "## Port changes", "",
    ]
    lines.extend(f"- `{old}` → `{new}`" for old, new in MOVED.items())
    lines.extend([
        "- Reparent the call-session, config, UT and ECBM implementations to the 12L legacy "
        "AIDL Stubs. The APK returns the implementations directly as Binder interfaces.",
        "- Replace removed listener helper bases with Object. The vendor proxies already "
        "implement their local callback dispatch.",
        "- Adapt 12L's installed call-session listener to the vendor callback queue. "
        "Start success and failure map to initiated and initiatedFailed. Callbacks retaining a "
        "session argument keep it. Legacy listeners supplied to createCallSession still work.",
        "- Track the open listener by service ID on both open paths and release it on close. "
        "The vendor close previously only enforced permission, so detached bridges could leak listeners.",
        "- Read the device VT flag by its 12L resource symbol. The Oreo APK inlined an "
        "obsolete framework resource ID in the config constructor.",
        "- Guard video JNI initialization, subscription changes and per-call video providers "
        "using the device VT flag. Oreo libimsmedia_jni depends on the two-argument "
        "Surface constructor, which the 12L libgui does not export.",
        "- Construct the immutable supplementary-service notification using its 12L "
        "constructor, retaining the original history parsing and default type.",
        "", "## Generated overrides", "",
    ])
    lines.extend(f"- `{owner}->{member}`" for owner, member in added)
    if not added:
        lines.append("The concrete APK classes already satisfy the abstract contracts.")
    for label, entries in (
        ("Known runtime gaps", [key for key in final if key[3] in failures]),
        ("Resolved pre-port mismatches", fixed),
        ("OK references", [key for key in final if key[3] == "OK"]),
    ):
        lines.extend(["", "## " + label, ""])
        for key in sorted(entries):
            op, owner, member, status, detail = key
            target = owner + ("->" + member if member else "")
            suffix = f" ({detail})" if detail else ""
            paths = ""
            if status != "OK":
                paths = " — " + ", ".join(f"`{path}`"
                                         for path in sorted(final.get(key, baseline.get(key))))
            lines.append(f"- {status} `{op} {target}`{suffix}{paths}")
        if not entries:
            lines.append("None.")
    lines.extend([
        "", "## Runtime limits", "",
        "- The vendor never implemented capability reads. The patched getFeatureValue "
        "replies unknown/failed after its original permission check, releasing the 12L "
        "compat wait without inventing modem state. Capability writes use the original requests.",
        "- The generated transfer, RTT, RTP extension and newer UT methods return "
        "unsupported defaults.",
    ])
    return summary, "\n".join(lines) + "\n"


def main():
    if not sys.flags.isolated:
        raise SystemExit("Run with python3 -I")
    if hashlib.sha256(INPUT.read_bytes()).hexdigest() != SHA256:
        raise SystemExit(f"Unexpected SHA-256 for {INPUT}")
    jars = framework_jars()
    framework = Framework(jars)
    with tempfile.TemporaryDirectory(prefix="talkman-ims-", dir="/tmp") as directory:
        work = Path(directory)
        disassembly = work / "disassembly"
        disassembly.mkdir()
        subprocess.run(["java", "-jar", TOOLS / "baksmali.jar", "disassemble", INPUT,
                        "-o", disassembly], cwd=work, check=True)
        files = {path.relative_to(disassembly): path.read_text(encoding="utf-8")
                 for path in sorted(disassembly.rglob("*.smali"))}
        baseline = audit(files, framework)
        rewrites = patch(files, framework)
        added = complete_stubs(files, framework)
        final = audit(files, framework)
        for path, body in files.items():
            (disassembly / path).write_text(body, encoding="utf-8")
        dex = work / "classes.dex"
        # The bundled assembler can assign different code offsets with parallel jobs.
        subprocess.run(["java", "-jar", TOOLS / "smali.jar", "assemble", "--jobs", "1",
                        "-o", dex, *(disassembly / path for path in sorted(files))],
                       cwd=work, check=True)
        apk = work / "ims.apk"
        with ZipFile(INPUT) as original, ZipFile(apk, "w") as ported:
            for entry in original.infolist():
                if entry.filename.upper().startswith("META-INF/"):
                    continue
                data = dex.read_bytes() if entry.filename == "classes.dex" else original.read(entry)
                ported.writestr(entry, data)
        summary, report = report_for(baseline, final, rewrites, added, jars, apk)
        destination = HERE / "prebuilt"
        destination.mkdir(exist_ok=True)
        (destination / "ims.apk").write_bytes(apk.read_bytes())
        (HERE / "port-report.md").write_text(report, encoding="utf-8")
        print(summary)
        print(report, end="")


if __name__ == "__main__":
    main()
