FROM debian:bookworm-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends g++ make \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY Makefile .
COPY include include
COPY src src
RUN make

FROM debian:bookworm-slim
RUN useradd -r -m -d /data redis && mkdir -p /data && chown redis /data
COPY --from=build /src/my_redis_server /usr/local/bin/my_redis_server
USER redis
WORKDIR /data
VOLUME /data
EXPOSE 6379
ENTRYPOINT ["my_redis_server"]
CMD ["6379", "268435456", "wtinylfu"]