# Windows MSI

The x64 package installs AntColonySim for the current account. Fresh installs default to `%LOCALAPPDATA%\Programs\AntColonySim`. Setup shows the release notes and asks for the original English DOS VGA SimAnt directory. The bundled importer validates that installation and prepares the data required to start the game. The **AntColonySim** Start menu shortcut opens the app with the prepared directory. [Windows Installer installed-file custom actions](https://learn.microsoft.com/en-us/windows/win32/msi/custom-action-type-18)

The ZIP staging directory is the MSI's input. It contains the application, importer, README, release notes, and notices. The MSI builder reads `branding/engine.ico` for Programs and Features. The Start menu shortcut uses the same artwork embedded in the executable. [Build dependencies](../packaging/requirements-windows.txt) · [Windows Installer icon table](https://learn.microsoft.com/en-us/windows/win32/msi/icon-table)

The MSI builder requires Windows Python with `msilib`. Python 3.12 includes that module. For Python 3.13 or later, install the external build dependency with `py -3 -m pip install python-msilib==0.7.3` in the Python environment used by the packaging script. Players do not need Python. [Python documentation](https://docs.python.org/3/library/msilib.html) · [Package release](https://pypi.org/project/python-msilib/0.7.3/)

~~~powershell
py -3 -B .\tools\build_msi.py --payload '.\build\packages\payload' --version 0.1.3 --output '.\build\packages\antcolonysim-0.1.3-windows-x64-playtest.msi'
~~~

For a silent install, pass an absolute source directory through DOSDIR and keep the verbose log.

~~~powershell
msiexec.exe /i '.\build\packages\antcolonysim-0.1.3-windows-x64-playtest.msi' /qn /norestart 'DOSDIR=D:\Games\SimAnt' /l*v '.\setup.log'
~~~

Upgrades from the earlier per-user MSI reuse the registered install folder and DOS source. The package retains the upgrade family and derives each ProductCode from the release version. Setup verifies the DOS source before starting the transaction. Windows Installer removes the previous package’s own files and shortcut, then installs the renamed application and shortcut. Importer failure aborts the transaction and rolls back MSI-owned changes. Prepared data and saves stay in their existing directories through upgrades and uninstall. [Rollback and upgrade sequencing](https://learn.microsoft.com/en-us/windows/win32/msi/removeexistingproducts-action)

The package tests check the exact file inventory, icon stream, folder controls, release notes, and upgrade sequence without launching setup. [Package tests](../tests/test_build_msi.py)

~~~powershell
py -3 -B -m unittest discover -s tests -p test_build_msi.py
~~~
