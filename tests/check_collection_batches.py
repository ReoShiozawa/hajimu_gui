"""指定された実プラグインを一時領域で読み込む。ユーザー側のインストールを変更しない。"""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parent
with tempfile.TemporaryDirectory(prefix="hajimu-collection-api-") as tmp:
    target=Path(tmp)
    (target/"hajimu_gui.hjp").symlink_to(Path(os.environ["GUI_PLUGIN"]).resolve(strict=True))
    for name in ["test_virtual_tree.jp","test_virtual_table.jp","test_virtual_tree_patch.jp","test_virtual_table_paste.jp"]:
        source=(root/name).read_text(encoding="utf-8").replace('"hajimu_gui"','"./hajimu_gui.hjp"')
        entry=target/name
        entry.write_text(source,encoding="utf-8")
        run=subprocess.run([os.environ["HAJIMU"],str(entry)],cwd=target,capture_output=True,text=True,timeout=90)
        if run.returncode:
            raise SystemExit(run.stderr+"\n"+run.stdout)
        print(name+": "+run.stdout.splitlines()[-1])
