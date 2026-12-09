"""ASGI entry point: uvicorn shadownet.main:app"""

import logging

from .app import create_app

logging.basicConfig(level=logging.INFO, format="%(levelname)s %(name)s: %(message)s")
app = create_app()
