"""Current module DSL/package fixtures, used only by native probes."""
import re


def stage(application, entry, kind="view"):
    return {"application": application.replace("-", "_"), "provider": "app", "root": "",
            "entry": entry + "#Default", "kind": kind,
            "requires": ["Prism.Controls", "Prism.Core", "Prism.Loading"],
            "sources": [{"id": "app", "kind": "directory", "path": "."}], "modules": [],
            "resources": [{"authority": "Fixture.App", "source": "assets"}]}


def migrate_package_fixture(package, manifest):
    """Qualify test-authored bodies, including intentionally invalid negative cases."""
    kinds = {"status": "String", "caption": "String", "future": "String", "progress": "Number",
             "show": "Boolean", "ink": "Color"}
    tokens = re.compile(r'"(?:\\.|[^"\\])*"|//[^\n]*|\b[A-Za-z_][\w]*\b')
    controls = set("Box HStack VStack Card Text Button Icon IconButton Image Progress InteractionTarget Visual Slot Separator Checkbox Radio RadioGroup Segment SegmentGroup Slider ScrollView TextField TextArea Tooltip Popup Menu MenuItem MenuBack Contour Move Line Cubic Close Gesture".split())
    for path in package.rglob("*.prism"):
        body = path.read_text(encoding="utf-8")
        loading = body.lstrip().startswith("Interface(")
        parameters = ", ".join(name + ": C." + kinds.get(name, "String") + ("" if loading else " = " + {"String": '""', "Number": "0", "Boolean": "false", "Color": "#FFFFFFFF"}[kinds.get(name, "String")])
                               for name in sorted(set(re.findall(r'\$(\w+)', body))))
        def qualify(match):
            name = match.group()
            return ("U." if name in controls else "L." if name in {"Interface", "Binding", "Component"} else "") + name
        images = sorted(set(re.findall(r'Image\("([^"]+)"', body)))
        imports = ""
        for index, image in enumerate(images):
            alias = "Asset" + str(index)
            imports += 'import resource "res://Fixture.App/' + image + '" as ' + alias + ';\n'
            body = body.replace('Image("' + image + '"', 'Image(' + alias)
        imports += "import Prism.Controls as U; import Prism.Core as C; import Prism.Loading as L;\n"
        body = re.sub(r'(layout|source):\s*"([^"]+\.prism)"', r'\1: "\2#Default"', body)
        path.write_text(imports + "export document Default" +
                        ("(" + parameters + ")" if parameters else "") + " {\n" +
                        tokens.sub(qualify, body) + "\n}\n", encoding="utf-8")
    entry = manifest.pop("ui")
    is_loading = "L.Interface(" in (package / entry).read_text(encoding="utf-8")
    manifest["frontend"] = {"master": stage("Fixture.App", entry, "loading" if is_loading else "view")}
    preview = manifest.pop("preview", None)
    if preview:
        manifest["frontend"]["preview"] = stage("Fixture.App", preview)
