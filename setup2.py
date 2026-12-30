import setuptools, sys, os, shutil, glob
from setuptools.dist import Distribution
try:
    from setuptools.command.bdist_wheel import bdist_wheel as _bdist_wheel
except ImportError:
    from wheel.bdist_wheel import bdist_wheel as _bdist_wheel


class BinaryDistribution(Distribution):
    def has_ext_modules(self):
        return True


class Abi3BdistWheel(_bdist_wheel):
    def run(self):
        # Clear stale build/lib* staging dirs so binaries from another platform never leak in.
        for stale in glob.glob(os.path.join("build", "lib*")):
            shutil.rmtree(stale, ignore_errors=True)
        super().run()

    def get_tag(self):
        _, _, plat_name = super().get_tag()
        return "cp38", "abi3", plat_name

this_directory = os.path.abspath(os.path.dirname(__file__))
readme_path = os.path.join(this_directory, "README.md")
if os.path.exists(readme_path):
    with open(readme_path, encoding="utf-8") as f:
        long_description = f.read()
else:
    long_description = ""
Version = "3.3.0"

Plat = sys.platform

print(Plat)

setuptools.setup(
    name="sr-vulkan",
    version=Version,
    author="tonquer, mengnitj",
    license="BSD-3-Clause",
    license_files=["LICENSE", "THIRD_PARTY_NOTICES.md"],
    author_email="mengnitj@gmail.com",
    description="Cross-platform Python super-resolution library powered by ncnn & Vulkan (Waifu2x, Real-CUGAN, RealSR, Real-ESRGAN) with 16-bit image, multi-format codec, and video support.",
    long_description=long_description,
    long_description_content_type="text/markdown",
    url="https://github.com/moecodelab/sr-ncnn-vulkan",
    packages=setuptools.find_packages(),
    install_requires=[],
    classifiers=[
        "Operating System :: OS Independent",
        "Programming Language :: Python :: 3",
        "Programming Language :: Python :: 3.8",
        "Programming Language :: Python :: 3.9",
        "Programming Language :: Python :: 3.10",
        "Programming Language :: Python :: 3.11",
        "Programming Language :: Python :: 3.12",
        "Programming Language :: Python :: 3.13",
        "Programming Language :: Python :: 3.14",
        "Programming Language :: Python :: 3.15",
        "Programming Language :: Python :: 3.16",
        "License :: OSI Approved :: BSD License",
    ],
    entry_points={
        "pyinstaller40": [
            "hook-dirs = sr_vulkan:get_hook_dirs"
        ]
    },
    python_requires=">=3.8",
    include_package_data=False,
    package_data={
        "sr_vulkan": ["*.pyd", "*.so", "*.pyi", "py.typed", "*.bin", "*.param"],
    },
    distclass=BinaryDistribution,
    cmdclass={"bdist_wheel": Abi3BdistWheel},
)
# NOTE: sr_vulkan builds with Py_LIMITED_API=0x03080000 (cp38-abi3) by default, so one wheel works on Python 3.8+:
# python setup2.py bdist_wheel --plat-name=win_amd64
# python3 setup2.py bdist_wheel --plat-name=manylinux_2_35_aarch64
# python3 setup2.py bdist_wheel --plat-name=android_24_arm64_v8a
# python3 setup2.py bdist_wheel --plat-name=macosx_10_9_universal2