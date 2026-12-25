import setuptools, sys, os

this_directory = os.path.abspath(os.path.dirname(__file__))
with open(os.path.join(this_directory, "README.md"), encoding="utf-8") as f:
    long_description = f.read()
readme_path = os.path.join(this_directory, "README.md")
if os.path.exists(readme_path):
    with open(readme_path, encoding="utf-8") as f:
        long_description = f.read()
else:
    long_description = ""
Version = "3.2.0"

Plat = sys.platform

print(Plat)

setuptools.setup(
    name="sr-vulkan",
    version=Version,
    author="tonquer",
    license="MIT",
    author_email="tonquer@qq.com",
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
        "License :: OSI Approved :: MIT License",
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
)
# NOTE: sr_vulkan does not use Py_LIMITED_API (abi3); package one wheel per CPython minor version:
# python setup2.py bdist_wheel --plat-name=win-amd64 --python-tag=cp311 --abi-tag=cp311
# python3 setup2.py bdist_wheel --plat-name=manylinux_2_31_aarch64 --python-tag=cp311 --abi-tag=cp311
# python3 setup2.py bdist_wheel --plat-name=macosx_10_9_universal2 --python-tag=cp311 --abi-tag=cp311